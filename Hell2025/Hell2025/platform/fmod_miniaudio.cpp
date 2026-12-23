// Stand-in for the FMOD Core library on platforms where the repo ships no FMOD binary (macOS, Linux).
// Implements exactly the functions Hell/Audio/Audio.cpp calls, on top of miniaudio.
// If Audio.cpp starts using more of FMOD, the linker names the missing function.

#include "fmod.hpp"

#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include "miniaudio/miniaudio.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {
    constexpr uint32_t MAX_CHANNELS = 512;

    struct SoundImpl {
        ma_sound source{};       // Never played. Holds the decoded data that every channel shares.
        float sampleRate = 44100.0f;
    };

    struct ChannelImpl {
        ma_sound sound{};
        float sampleRate = 44100.0f;
        uint32_t generation = 1;
        bool inUse = false;
        bool paused = false;
    };

    struct SystemImpl {
        ma_engine engine{};
        bool initialized = false;
        std::vector<std::unique_ptr<SoundImpl>> sounds;
        std::array<ChannelImpl, MAX_CHANNELS> channels;
        uint32_t searchStart = 0;
        int channelGroup = 0;

        ~SystemImpl();
    };

    std::unique_ptr<SystemImpl> g_impl;

    // FMOD channel pointers are handles that go stale once the channel is reused, so encode index + generation
    FMOD::Channel* ToHandle(uint32_t index) {
        const uintptr_t value = (static_cast<uintptr_t>(g_impl->channels[index].generation) << 16) | (index + 1);
        return reinterpret_cast<FMOD::Channel*>(value);
    }

    ChannelImpl* FromHandle(const void* handle) {
        if (!g_impl) return nullptr;
        const uintptr_t value = reinterpret_cast<uintptr_t>(handle);
        const uint32_t slot = static_cast<uint32_t>(value & 0xffff);
        if (slot == 0 || slot > MAX_CHANNELS) return nullptr;
        ChannelImpl& channel = g_impl->channels[slot - 1];
        return channel.inUse && channel.generation == static_cast<uint32_t>(value >> 16) ? &channel : nullptr;
    }

    void FreeChannel(ChannelImpl& channel) {
        ma_sound_uninit(&channel.sound);
        channel.inUse = false;
        channel.paused = false;
        channel.generation++;
    }

    // The sound thread reads from the engine until ma_engine_uninit() has stopped it, so that has to happen before the memory is freed
    SystemImpl::~SystemImpl() {
        if (!initialized) return;
        for (ChannelImpl& channel : channels) {
            if (channel.inUse) FreeChannel(channel);
        }
        for (auto& sound : sounds) ma_sound_uninit(&sound->source);
        ma_engine_uninit(&engine);
    }

    bool IsFinished(const ChannelImpl& channel) {
        return !channel.paused && !ma_sound_is_playing(&channel.sound);
    }
}

FMOD_RESULT F_API FMOD_System_Create(FMOD_SYSTEM** system, unsigned int) {
    g_impl = std::make_unique<SystemImpl>();
    *system = reinterpret_cast<FMOD_SYSTEM*>(g_impl.get());
    return FMOD_OK;
}

namespace FMOD {
    FMOD_RESULT F_API System::setDSPBufferSize(unsigned int, int) {
        return FMOD_OK; // miniaudio picks a low latency period by itself
    }

    FMOD_RESULT F_API System::init(int, FMOD_INITFLAGS, void*) {
        ma_engine_config config = ma_engine_config_init();
        ma_result result = ma_engine_init(&config, &g_impl->engine);

        if (result != MA_SUCCESS) {
            // No sound card (e.g. a build server): keep running silently instead of failing every call
            std::cerr << "Audio: no output device (" << ma_result_description(result) << "), running silently\n";
            config.noDevice = MA_TRUE;
            config.channels = 2;
            config.sampleRate = 48000;
            result = ma_engine_init(&config, &g_impl->engine);
        }

        g_impl->initialized = result == MA_SUCCESS;
        return g_impl->initialized ? FMOD_OK : FMOD_ERR_OUTPUT_INIT;
    }

    FMOD_RESULT F_API System::release() {
        g_impl.reset();
        return FMOD_OK;
    }

    FMOD_RESULT F_API System::update() {
        for (ChannelImpl& channel : g_impl->channels) {
            if (channel.inUse && IsFinished(channel)) FreeChannel(channel);
        }
        return FMOD_OK;
    }

    FMOD_RESULT F_API System::createChannelGroup(const char*, ChannelGroup** channelgroup) {
        *channelgroup = reinterpret_cast<ChannelGroup*>(&g_impl->channelGroup); // Audio.cpp never uses it
        return FMOD_OK;
    }

    FMOD_RESULT F_API System::createSound(const char* path, FMOD_MODE, FMOD_CREATESOUNDEXINFO*, Sound** sound) {
        *sound = nullptr;
        if (!g_impl->initialized) return FMOD_ERR_UNINITIALIZED;

        auto impl = std::make_unique<SoundImpl>();
        const ma_uint32 flags = MA_SOUND_FLAG_DECODE | MA_SOUND_FLAG_NO_SPATIALIZATION;
        if (ma_sound_init_from_file(&g_impl->engine, path, flags, nullptr, nullptr, &impl->source) != MA_SUCCESS) {
            std::cerr << "Audio: failed to load " << path << "\n";
            return FMOD_ERR_FILE_NOTFOUND;
        }

        ma_uint32 sampleRate = 0;
        ma_sound_get_data_format(&impl->source, nullptr, nullptr, &sampleRate, nullptr, 0);
        if (sampleRate > 0) impl->sampleRate = static_cast<float>(sampleRate);

        *sound = reinterpret_cast<Sound*>(impl.get());
        g_impl->sounds.push_back(std::move(impl));
        return FMOD_OK;
    }

    FMOD_RESULT F_API System::playSound(Sound* sound, ChannelGroup*, bool paused, Channel** channel) {
        *channel = nullptr;
        if (!sound) return FMOD_ERR_INVALID_PARAM;

        SoundImpl& source = *reinterpret_cast<SoundImpl*>(sound);
        for (uint32_t i = 0; i < MAX_CHANNELS; i++) {
            const uint32_t index = (g_impl->searchStart + i) % MAX_CHANNELS;
            ChannelImpl& target = g_impl->channels[index];
            if (target.inUse) continue;

            const ma_uint32 flags = MA_SOUND_FLAG_NO_SPATIALIZATION;
            if (ma_sound_init_copy(&g_impl->engine, &source.source, flags, nullptr, &target.sound) != MA_SUCCESS) {
                return FMOD_ERR_INTERNAL;
            }
            target.inUse = true;
            target.paused = paused;
            target.sampleRate = source.sampleRate;
            if (!paused) ma_sound_start(&target.sound);

            g_impl->searchStart = index + 1;
            *channel = ToHandle(index);
            return FMOD_OK;
        }
        return FMOD_ERR_CHANNEL_ALLOC;
    }

    FMOD_RESULT F_API ChannelControl::stop() {
        ChannelImpl* channel = FromHandle(this);
        if (!channel) return FMOD_ERR_INVALID_HANDLE;
        FreeChannel(*channel);
        return FMOD_OK;
    }

    FMOD_RESULT F_API ChannelControl::isPlaying(bool* isplaying) {
        *isplaying = false;
        ChannelImpl* channel = FromHandle(this);
        if (!channel) return FMOD_ERR_INVALID_HANDLE;
        *isplaying = !IsFinished(*channel);
        return FMOD_OK;
    }

    FMOD_RESULT F_API ChannelControl::setPaused(bool paused) {
        ChannelImpl* channel = FromHandle(this);
        if (!channel) return FMOD_ERR_INVALID_HANDLE;
        channel->paused = paused;
        paused ? ma_sound_stop(&channel->sound) : ma_sound_start(&channel->sound);
        return FMOD_OK;
    }

    FMOD_RESULT F_API ChannelControl::setVolume(float volume) {
        ChannelImpl* channel = FromHandle(this);
        if (!channel) return FMOD_ERR_INVALID_HANDLE;
        ma_sound_set_volume(&channel->sound, volume);
        return FMOD_OK;
    }

    FMOD_RESULT F_API ChannelControl::getVolume(float* volume) {
        ChannelImpl* channel = FromHandle(this);
        if (!channel) return FMOD_ERR_INVALID_HANDLE;
        *volume = ma_sound_get_volume(&channel->sound);
        return FMOD_OK;
    }

    FMOD_RESULT F_API ChannelControl::setMode(FMOD_MODE mode) {
        ChannelImpl* channel = FromHandle(this);
        if (!channel) return FMOD_ERR_INVALID_HANDLE;
        ma_sound_set_looping(&channel->sound, (mode & FMOD_LOOP_NORMAL) != 0);
        return FMOD_OK;
    }

    FMOD_RESULT F_API Channel::setLoopCount(int loopcount) {
        ChannelImpl* channel = FromHandle(this);
        if (!channel) return FMOD_ERR_INVALID_HANDLE;
        if (loopcount == 0) ma_sound_set_looping(&channel->sound, MA_FALSE);
        return loopcount > 0 ? FMOD_ERR_UNSUPPORTED : FMOD_OK; // The game only loops forever
    }

    FMOD_RESULT F_API Channel::getFrequency(float* frequency) {
        ChannelImpl* channel = FromHandle(this);
        if (!channel) return FMOD_ERR_INVALID_HANDLE;
        *frequency = channel->sampleRate * ma_sound_get_pitch(&channel->sound);
        return FMOD_OK;
    }

    FMOD_RESULT F_API Channel::setFrequency(float frequency) {
        ChannelImpl* channel = FromHandle(this);
        if (!channel) return FMOD_ERR_INVALID_HANDLE;
        ma_sound_set_pitch(&channel->sound, frequency / channel->sampleRate);
        return FMOD_OK;
    }
}
