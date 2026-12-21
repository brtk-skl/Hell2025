// Prints what Metal offers on this machine. KosmicKrisp only accepts a device
// that reports MTLGPUFamilyMetal4 (src/kosmickrisp/bridge/mtl_device.m).
#import <Cocoa/Cocoa.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

int main(void) {
  @autoreleasepool {
    printf("macOS: %s\n", NSProcessInfo.processInfo.operatingSystemVersionString.UTF8String);
    printf("screens: %lu\n", (unsigned long)NSScreen.screens.count);
    for (NSScreen *s in NSScreen.screens)
      printf("  %.0fx%.0f scale %.1f\n", s.frame.size.width, s.frame.size.height, s.backingScaleFactor);
    NSArray<id<MTLDevice>> *devs = MTLCopyAllDevices();
    printf("Metal devices: %lu\n", (unsigned long)devs.count);
    for (id<MTLDevice> d in devs) {
      printf("device: %s\n", d.name.UTF8String);
      printf("  architecture: %s\n", d.architecture.name.UTF8String);
      struct { const char *n; NSInteger f; } fams[] = {
        {"Apple1", 1001}, {"Apple2", 1002}, {"Apple3", 1003}, {"Apple4", 1004}, {"Apple5", 1005},
        {"Apple6", 1006}, {"Apple7", 1007}, {"Apple8", 1008}, {"Apple9", 1009}, {"Apple10", 1010}, {"Apple11", 1011},
        {"Mac1", 2001}, {"Mac2", 2002}, {"Common1", 3001}, {"Common2", 3002}, {"Common3", 3003},
        {"Metal3", 5001}, {"Metal4", 5002}};
      for (unsigned i = 0; i < sizeof(fams) / sizeof(fams[0]); i++)
        printf("  MTLGPUFamily%-8s %s\n", fams[i].n, [d supportsFamily:(MTLGPUFamily)fams[i].f] ? "yes" : "no");
      printf("  argument buffers tier: %lu\n", (unsigned long)d.argumentBuffersSupport + 1);
      printf("  maxArgumentBufferSamplerCount: %lu\n", (unsigned long)d.maxArgumentBufferSamplerCount);
      printf("  BC textures: %d, 32 bit float filtering: %d\n", d.supportsBCTextureCompression, d.supports32BitFloatFiltering);
      printf("  max buffer length: %lu, recommended working set: %llu\n", (unsigned long)d.maxBufferLength, d.recommendedMaxWorkingSetSize);
      printf("  low power %d, headless %d, unified memory %d\n", d.isLowPower, d.isHeadless, d.hasUnifiedMemory);
      if (@available(macOS 26.0, *)) {
        @try {
          id q = [d newMTL4CommandQueue];
          printf("  newMTL4CommandQueue: %s\n", q ? "ok" : "nil");
        } @catch (NSException *e) { printf("  newMTL4CommandQueue threw: %s\n", e.reason.UTF8String); }
        @try {
          id a = [d newCommandAllocator];
          printf("  newCommandAllocator (Metal 4): %s\n", a ? "ok" : "nil");
        } @catch (NSException *e) { printf("  newCommandAllocator threw: %s\n", e.reason.UTF8String); }
        @try {
          NSError *err = nil;
          id c = [d newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&err];
          printf("  newCompilerWithDescriptor (Metal 4): %s %s\n", c ? "ok" : "nil", err ? err.localizedDescription.UTF8String : "");
        } @catch (NSException *e) { printf("  newCompiler threw: %s\n", e.reason.UTF8String); }
      }
      const char *src = "#include <metal_stdlib>\nusing namespace metal;\nkernel void f(device uint *b [[buffer(0)]], uint i [[thread_position_in_grid]]) { b[i] = i; }\n";
      for (int maj = 3; maj <= 4; maj++) {
        MTLCompileOptions *o = [MTLCompileOptions new];
        o.languageVersion = (MTLLanguageVersion)(maj << 16);
        NSError *err = nil;
        id lib = [d newLibraryWithSource:@(src) options:o error:&err];
        printf("  MSL %d.0 runtime compile: %s %s\n", maj, lib ? "ok" : "fail", err ? err.localizedDescription.UTF8String : "");
      }
    }
  }
  return 0;
}
