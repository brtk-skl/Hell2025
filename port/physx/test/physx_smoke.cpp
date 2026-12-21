// Smoke test for the static PhysX libraries. Uses the same parts of PhysX as the game:
// TGS solver, CPU dispatcher, contact reports, convex/triangle/height field cooking, capsule controller, D6 joints,
// scene queries. Exits with 1 if any result is implausible or PhysX reports an error.
#include <physx/PxPhysicsAPI.h>
#include <physx/extensions/PxCollectionExt.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <typeinfo>
#include <vector>

using namespace physx;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(condition, ...)                                          \
    do {                                                               \
        ++g_checks;                                                    \
        if (!(condition)) {                                            \
            ++g_failures;                                              \
            std::printf("  FAILED line %d: %s  ", __LINE__, #condition); \
            std::printf(__VA_ARGS__);                                  \
            std::printf("\n");                                         \
        }                                                              \
    } while (0)

static bool Near(float a, float b, float tolerance) { return std::isfinite(a) && std::fabs(a - b) <= tolerance; }

// Classes derived from PhysX interfaces in a translation unit with RTTI and exceptions
struct ErrorCallback : PxErrorCallback {
    int count = 0;
    void reportError(PxErrorCode::Enum code, const char* message, const char* file, int line) override {
        ++count;
        std::printf("  PhysX message %d: %s (%s:%d)\n", int(code), message, file, line);
    }
};

struct ContactCallback : PxSimulationEventCallback {
    int contacts = 0;
    void onConstraintBreak(PxConstraintInfo*, PxU32) override {}
    void onWake(PxActor**, PxU32) override {}
    void onSleep(PxActor**, PxU32) override {}
    void onTrigger(PxTriggerPair*, PxU32) override {}
    void onAdvance(const PxRigidBody* const*, const PxTransform*, const PxU32) override {}
    void onContact(const PxContactPairHeader& header, const PxContactPair* pairs, PxU32 count) override {
        for (PxU32 i = 0; i < count; i++) {
            PxContactPairPoint points[16];
            const PxU32 n = pairs[i].extractContacts(points, 16);
            for (PxU32 p = 0; p < n; p++) {
                CHECK(points[p].position.isFinite() && points[p].impulse.isFinite(), "contact point is not finite");
            }
            contacts += int(n);
        }
        CHECK(header.actors[0] && header.actors[1], "contact without actors");
    }
};

struct ControllerHitCallback : PxUserControllerHitReport {
    int shapeHits = 0;
    void onShapeHit(const PxControllerShapeHit&) override { ++shapeHits; }
    void onControllerHit(const PxControllersHit&) override {}
    void onObstacleHit(const PxControllerObstacleHit&) override {}
};

struct IgnoreActorFilter : PxQueryFilterCallback {
    const PxRigidActor* ignored = nullptr;
    PxQueryHitType::Enum preFilter(const PxFilterData&, const PxShape*, const PxRigidActor* actor, PxHitFlags&) override {
        return actor == ignored ? PxQueryHitType::eNONE : PxQueryHitType::eBLOCK;
    }
    PxQueryHitType::Enum postFilter(const PxFilterData&, const PxQueryHit&, const PxShape*, const PxRigidActor*) override { return PxQueryHitType::eBLOCK; }
};

static PxFilterFlags ContactReportFilterShader(PxFilterObjectAttributes, PxFilterData, PxFilterObjectAttributes, PxFilterData, PxPairFlags& pairFlags, const void*, PxU32) {
    pairFlags = PxPairFlag::eCONTACT_DEFAULT | PxPairFlag::eNOTIFY_TOUCH_FOUND | PxPairFlag::eNOTIFY_CONTACT_POINTS;
    return PxFilterFlag::eDEFAULT;
}

static PxDefaultAllocator g_allocator;
static ErrorCallback g_errors;
static PxFoundation* g_foundation = nullptr;
static PxPhysics* g_physics = nullptr;
static PxMaterial* g_material = nullptr;

static uint64_t HashBytes(uint64_t hash, const void* data, size_t size) {
    const unsigned char* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; i++) hash = (hash ^ bytes[i]) * 1099511628211ull;
    return hash;
}

static uint64_t HashPose(uint64_t hash, const PxTransform& pose) {
    const float values[7] = { pose.p.x, pose.p.y, pose.p.z, pose.q.x, pose.q.y, pose.q.z, pose.q.w };
    return HashBytes(hash, values, sizeof(values));
}

static PxScene* CreateScene(PxCpuDispatcher* dispatcher, PxSolverType::Enum solver, PxSimulationEventCallback* events) {
    PxSceneDesc desc(g_physics->getTolerancesScale());
    desc.gravity = PxVec3(0.0f, -9.81f, 0.0f);
    desc.solverType = solver;
    desc.sceneQueryUpdateMode = PxSceneQueryUpdateMode::eBUILD_ENABLED_COMMIT_ENABLED;
    desc.cpuDispatcher = dispatcher;
    desc.filterShader = ContactReportFilterShader;
    desc.simulationEventCallback = events;
    return g_physics->createScene(desc);
}

// Hexagonal prism, radius 2, from y = -0.5 to y = 0.5
static PxConvexMesh* CookConvex(float radius, float halfHeight) {
    std::vector<PxVec3> points;
    for (int i = 0; i < 6; i++) {
        const float angle = float(i) * PxPi / 3.0f;
        points.push_back(PxVec3(radius * PxCos(angle), -halfHeight, radius * PxSin(angle)));
        points.push_back(PxVec3(radius * PxCos(angle), halfHeight, radius * PxSin(angle)));
    }
    points.push_back(PxVec3(0.0f)); // inside, the hull must drop it

    PxConvexMeshDesc desc;
    desc.points.count = PxU32(points.size());
    desc.points.stride = sizeof(PxVec3);
    desc.points.data = points.data();
    desc.flags = PxConvexFlag::eSHIFT_VERTICES | PxConvexFlag::eCOMPUTE_CONVEX;

    PxCookingParams params(g_physics->getTolerancesScale());
    PxDefaultMemoryOutputStream stream;
    PxConvexMeshCookingResult::Enum result;
    CHECK(PxCookConvexMesh(params, desc, stream, &result), "convex cooking result %d", int(result));
    PxDefaultMemoryInputData input(stream.getData(), stream.getSize());
    PxConvexMesh* mesh = g_physics->createConvexMesh(input);
    CHECK(mesh, "no convex mesh");
    if (mesh) {
        CHECK(mesh->getNbVertices() == 12, "%u hull vertices", mesh->getNbVertices());
        CHECK(mesh->getNbPolygons() == 8, "%u hull polygons", mesh->getNbPolygons());
        PxReal mass; PxMat33 inertia; PxVec3 centre;
        mesh->getMassInformation(mass, inertia, centre);
        const float volume = 1.5f * std::sqrt(3.0f) * radius * radius * 2.0f * halfHeight;
        CHECK(Near(mass, volume, volume * 0.001f), "hull volume %f, expected %f", mass, volume);
    }
    return mesh;
}

// Flat square, 20 x 20 m in y = 0, centred on the origin
static PxTriangleMesh* CookFloorMesh() {
    const PxU32 quads = 16;
    const float size = 20.0f;
    std::vector<PxVec3> vertices;
    std::vector<PxU32> indices;
    for (PxU32 z = 0; z <= quads; z++) {
        for (PxU32 x = 0; x <= quads; x++) {
            vertices.push_back(PxVec3(size * (float(x) / quads - 0.5f), 0.0f, size * (float(z) / quads - 0.5f)));
        }
    }
    for (PxU32 z = 0; z < quads; z++) {
        for (PxU32 x = 0; x < quads; x++) {
            const PxU32 a = z * (quads + 1) + x, b = a + 1, c = a + quads + 1, d = c + 1;
            indices.insert(indices.end(), { a, c, b, b, c, d });
        }
    }
    PxTriangleMeshDesc desc;
    desc.points.count = PxU32(vertices.size());
    desc.points.stride = sizeof(PxVec3);
    desc.points.data = vertices.data();
    desc.triangles.count = PxU32(indices.size() / 3);
    desc.triangles.stride = 3 * sizeof(PxU32);
    desc.triangles.data = indices.data();
    CHECK(desc.isValid(), "triangle mesh description");

    PxCookingParams params(g_physics->getTolerancesScale());
    CHECK(PxValidateTriangleMesh(params, desc), "triangle mesh is not clean");
    PxTriangleMesh* mesh = PxCreateTriangleMesh(params, desc, g_physics->getPhysicsInsertionCallback());
    CHECK(mesh && mesh->getNbTriangles() == quads * quads * 2, "triangle mesh");
    return mesh;
}

// 33 x 33 samples, 20 x 20 m. Flat at 1 m in the middle, rising towards the border.
static const float kHeightScale = 4.0f / 32767.0f;
static PxHeightField* CookHeightField() {
    const PxU32 n = 33;
    std::vector<PxHeightFieldSample> samples(n * n);
    for (PxU32 row = 0; row < n; row++) {
        for (PxU32 column = 0; column < n; column++) {
            const float edge = PxMax(PxAbs(float(row) - 16.0f), PxAbs(float(column) - 16.0f)) / 16.0f;
            const float height = 1.0f + PxMax(0.0f, edge - 0.5f) * 2.0f;
            PxHeightFieldSample& sample = samples[row * n + column];
            sample.height = PxI16(std::lround(height / kHeightScale));
            sample.materialIndex0 = 0;
            sample.materialIndex1 = 0;
            sample.setTessFlag();
        }
    }
    PxHeightFieldDesc desc;
    desc.format = PxHeightFieldFormat::eS16_TM;
    desc.nbRows = n;
    desc.nbColumns = n;
    desc.samples.data = samples.data();
    desc.samples.stride = sizeof(PxHeightFieldSample);

    // Through a stream and directly: both must give the same field
    PxDefaultMemoryOutputStream stream;
    CHECK(PxCookHeightField(desc, stream), "height field cooking");
    PxDefaultMemoryInputData input(stream.getData(), stream.getSize());
    PxHeightField* fromStream = g_physics->createHeightField(input);
    PxHeightField* direct = PxCreateHeightField(desc, g_physics->getPhysicsInsertionCallback());
    CHECK(fromStream && direct, "height field");
    if (fromStream && direct) {
        CHECK(fromStream->getHeight(3.5f, 7.25f) == direct->getHeight(3.5f, 7.25f), "height fields differ");
        fromStream->release();
    }
    return direct;
}

static PxRigidDynamic* DropBox(PxScene* scene, const PxVec3& position) {
    PxRigidDynamic* box = PxCreateDynamic(*g_physics, PxTransform(position), PxBoxGeometry(0.5f, 0.5f, 0.5f), *g_material, 100.0f);
    CHECK(box && Near(box->getMass(), 100.0f, 0.01f), "box mass");
    scene->addActor(*box);
    return box;
}

static float TopOf(const PxRigidActor& actor) { return actor.getWorldBounds(1.0f).maximum.y; }

struct WorldResult {
    uint64_t hash = 14695981039346656037ull;
};

static WorldResult RunWorld(PxSolverType::Enum solver, PxU32 threads, bool verbose) {
    WorldResult result;
    ContactCallback contactCallback;
    ControllerHitCallback controllerCallback;
    PxDefaultCpuDispatcher* dispatcher = PxDefaultCpuDispatcherCreate(threads);
    CHECK(dispatcher && dispatcher->getWorkerCount() == threads, "dispatcher");
    PxScene* scene = CreateScene(dispatcher, solver, &contactCallback);
    CHECK(scene, "no scene");
    if (!scene) return result;

    // Three lanes along x: convex mesh (-40), triangle mesh (0), height field (40)
    PxConvexMesh* convexMesh = CookConvex(2.0f, 0.5f);
    PxConvexMesh* smallConvexMesh = CookConvex(0.5f, 0.25f);
    PxTriangleMesh* floorMesh = CookFloorMesh();
    PxHeightField* heightField = CookHeightField();

    const PxConvexMeshGeometry convexGeometry(convexMesh, PxMeshScale(1.0f), PxConvexMeshGeometryFlags(~PxConvexMeshGeometryFlag::eTIGHT_BOUNDS));
    PxRigidStatic* convexActor = PxCreateStatic(*g_physics, PxTransform(PxVec3(-40.0f, 0.5f, 0.0f)), convexGeometry, *g_material);
    PxRigidStatic* meshActor = PxCreateStatic(*g_physics, PxTransform(PxVec3(0.0f, 0.5f, 0.0f)), PxTriangleMeshGeometry(floorMesh), *g_material);
    const PxHeightFieldGeometry fieldGeometry(heightField, PxMeshGeometryFlags(), kHeightScale, 20.0f / 32.0f, 20.0f / 32.0f);
    CHECK(fieldGeometry.isValid(), "height field geometry");
    PxRigidStatic* fieldActor = PxCreateStatic(*g_physics, PxTransform(PxVec3(30.0f, 0.0f, -10.0f)), fieldGeometry, *g_material);
    scene->addActor(*convexActor);
    scene->addActor(*meshActor);
    scene->addActor(*fieldActor);

    struct Body { const char* name; PxRigidDynamic* actor; float restHeight; float floor; };
    std::vector<Body> bodies = {
        { "box on convex mesh", DropBox(scene, PxVec3(-40.0f, 4.0f, 0.0f)), 1.5f, 1.0f },
        { "box on triangle mesh", DropBox(scene, PxVec3(0.3f, 4.0f, 0.2f)), 1.0f, 0.5f },
        { "box on height field", DropBox(scene, PxVec3(40.1f, 4.0f, 0.2f)), 1.5f, 1.0f },
    };
    PxRigidDynamic* convexBody = PxCreateDynamic(*g_physics, PxTransform(PxVec3(-5.0f, 3.0f, 5.0f)),
        PxConvexMeshGeometry(smallConvexMesh), *g_material, 100.0f);
    scene->addActor(*convexBody);
    bodies.push_back({ "convex on triangle mesh", convexBody, 0.75f, 0.5f });

    // RTTI across the library boundary
    PxActor* baseActor = bodies[0].actor;
    CHECK(dynamic_cast<PxRigidDynamic*>(baseActor) == bodies[0].actor, "dynamic_cast");
    CHECK(dynamic_cast<PxRigidStatic*>(baseActor) == nullptr, "dynamic_cast to the wrong type");
    CHECK(typeid(*baseActor) != typeid(PxActor), "typeid");

    // D6 joint: a pendulum around x that gravity pulls against its 30 degree limit
    const PxVec3 pivot(0.0f, 10.0f, 30.0f);
    PxRigidDynamic* pendulum = PxCreateDynamic(*g_physics, PxTransform(pivot + PxVec3(0.0f, 0.0f, 1.0f)), PxBoxGeometry(0.1f, 0.1f, 0.5f), *g_material, 500.0f);
    scene->addActor(*pendulum);
    PxD6Joint* hinge = PxD6JointCreate(*g_physics, nullptr, PxTransform(pivot), pendulum, PxTransform(PxVec3(0.0f, 0.0f, -1.0f)));
    CHECK(hinge, "no D6 joint");
    hinge->setMotion(PxD6Axis::eTWIST, PxD6Motion::eLIMITED);
    hinge->setTwistLimit(PxJointAngularLimitPair(-PxPi / 6.0f, PxPi / 6.0f));

    // D6 joint with a slerp drive, as used by ragdolls: turns the body by 60 degrees and holds it there
    PxRigidDynamic* driven = PxCreateDynamic(*g_physics, PxTransform(PxVec3(0.0f, 10.0f, 40.0f)), PxBoxGeometry(0.2f, 0.4f, 0.2f), *g_material, 500.0f);
    scene->addActor(*driven);
    PxD6Joint* drive = PxD6JointCreate(*g_physics, nullptr, PxTransform(PxVec3(0.0f, 10.0f, 40.0f)), driven, PxTransform(PxIdentity));
    drive->setMotion(PxD6Axis::eTWIST, PxD6Motion::eFREE);
    drive->setMotion(PxD6Axis::eSWING1, PxD6Motion::eFREE);
    drive->setMotion(PxD6Axis::eSWING2, PxD6Motion::eFREE);
    drive->setDrive(PxD6Drive::eSLERP, PxD6JointDrive(200.0f, 30.0f, PX_MAX_F32, true));
    const PxQuat driveTarget(PxPi / 3.0f, PxVec3(1.0f, 2.0f, 3.0f).getNormalized());
    drive->setDrivePosition(PxTransform(driveTarget));

    // Capsule controller on the triangle mesh, walking towards a wall at x = 6
    PxRigidStatic* wall = PxCreateStatic(*g_physics, PxTransform(PxVec3(6.5f, 2.0f, -5.0f)), PxBoxGeometry(0.5f, 2.0f, 3.0f), *g_material);
    scene->addActor(*wall);
    PxControllerManager* controllers = PxCreateControllerManager(*scene);
    CHECK(controllers, "no controller manager");
    PxCapsuleControllerDesc controllerDesc;
    controllerDesc.height = 1.0f;
    controllerDesc.radius = 0.3f;
    controllerDesc.position = PxExtendedVec3(0.0, 2.5, -5.0);
    controllerDesc.material = g_material;
    controllerDesc.stepOffset = 0.25f;
    controllerDesc.contactOffset = 0.001f;
    controllerDesc.scaleCoeff = 0.99f;
    controllerDesc.slopeLimit = PxCos(PxPi * 80.0f / 180.0f);
    controllerDesc.reportCallback = &controllerCallback;
    PxController* controller = controllers->createController(controllerDesc);
    CHECK(controller, "no capsule controller");

    const float dt = 1.0f / 60.0f;
    bool groundedOnce = false, hitWall = false;
    float walkedBeforeWall = 0.0f;
    for (int step = 0; step < 300; step++) {
        const PxControllerCollisionFlags flags = controller->move(PxVec3(2.0f * dt, -9.81f * dt * 0.5f, 0.0f), 0.0f, dt, PxControllerFilters());
        groundedOnce |= bool(flags & PxControllerCollisionFlag::eCOLLISION_DOWN);
        if (!hitWall) walkedBeforeWall = float(controller->getPosition().x);
        hitWall |= bool(flags & PxControllerCollisionFlag::eCOLLISION_SIDES);

        scene->simulate(dt);
        PxU32 error = 0;
        CHECK(scene->fetchResults(true, &error) && error == 0, "step %d, error %u", step, error);

        bool finite = true;
        for (const Body& body : bodies) {
            const PxTransform pose = body.actor->getGlobalPose();
            finite &= pose.isFinite() && body.actor->getLinearVelocity().isFinite() && body.actor->getAngularVelocity().isFinite();
            CHECK(pose.p.y > body.floor, "%s fell through in step %d: y = %f", body.name, step, pose.p.y);
        }
        finite &= pendulum->getGlobalPose().isFinite() && driven->getGlobalPose().isFinite();
        CHECK(finite, "pose or velocity is not finite in step %d", step);
        if (!finite) break;
    }

    if (verbose) std::printf("  %-26s %9s %9s %9s %10s\n", "body", "x", "y", "z", "expected y");
    for (const Body& body : bodies) {
        const PxTransform pose = body.actor->getGlobalPose();
        if (verbose) std::printf("  %-26s %9.5f %9.5f %9.5f %10.2f\n", body.name, pose.p.x, pose.p.y, pose.p.z, body.restHeight);
        CHECK(Near(pose.p.y, body.restHeight, 0.02f), "%s rests at y = %f, expected %f", body.name, pose.p.y, body.restHeight);
        CHECK(body.actor->getLinearVelocity().magnitude() < 0.05f, "%s still moves", body.name);
        result.hash = HashPose(result.hash, pose);
    }
    CHECK(contactCallback.contacts > 0, "no contact reports");

    // Joints
    {
        const PxTransform pose = pendulum->getGlobalPose();
        const float gap = (pose.transform(PxVec3(0.0f, 0.0f, -1.0f)) - pivot).magnitude();
        const float twist = hinge->getTwistAngle() * 180.0f / PxPi;
        const float driveError = 2.0f * PxAcos(PxMin(1.0f, PxAbs(driven->getGlobalPose().q.dot(driveTarget)))) * 180.0f / PxPi;
        if (verbose) std::printf("  D6 hinge: twist %.3f deg (limit 30), anchor gap %.6f m; D6 drive: error %.3f deg\n", twist, gap, driveError);
        CHECK(gap < 0.01f, "joint anchor drifted by %f", gap);
        CHECK(Near(PxAbs(twist), 30.0f, 1.5f), "twist angle %f", twist);
        CHECK(pose.p.y < pivot.y - 0.4f, "pendulum did not swing down: y = %f", pose.p.y);
        CHECK(driveError < 1.0f, "drive misses its target by %f degrees", driveError);
        result.hash = HashPose(HashPose(result.hash, pose), driven->getGlobalPose());
    }

    // Controller: walks 2 m/s for 5 s, the wall face is at x = 6, so it must stop at about 6 - 0.3
    {
        const PxExtendedVec3 position = controller->getPosition();
        const PxExtendedVec3 foot = controller->getFootPosition();
        if (verbose) std::printf("  controller: x %.4f (wall at 5.7), foot y %.4f (floor 0.5), side hit after x %.3f, %d shape hits\n",
            float(position.x), float(foot.y), walkedBeforeWall, controllerCallback.shapeHits);
        CHECK(groundedOnce, "controller never touched the ground");
        CHECK(hitWall, "controller never touched the wall");
        CHECK(Near(float(position.x), 5.7f, 0.02f), "controller x = %f", float(position.x));
        CHECK(Near(float(foot.y), 0.5f, 0.02f), "controller foot y = %f", float(foot.y));
        CHECK(Near(float(position.z), -5.0f, 0.02f), "controller z = %f", float(position.z));
        CHECK(controllerCallback.shapeHits > 0, "no controller hit callbacks");
        const double p[3] = { position.x, position.y, position.z };
        result.hash = HashBytes(result.hash, p, sizeof(p));
    }

    // Raycasts
    for (const Body& body : bodies) {
        const PxVec3 position = body.actor->getGlobalPose().p;
        const PxVec3 origin(position.x, 20.0f, position.z);
        PxRaycastBuffer hit;
        const bool found = scene->raycast(origin, PxVec3(0.0f, -1.0f, 0.0f), 100.0f, hit, PxHitFlag::eDEFAULT);
        CHECK(found && hit.hasBlock && hit.block.actor == body.actor, "ray missed %s", body.name);
        if (found) {
            CHECK(Near(hit.block.distance, 20.0f - TopOf(*body.actor), 0.02f), "%s: ray distance %f", body.name, hit.block.distance);
            CHECK(hit.block.normal.y > 0.99f, "%s: ray normal y %f", body.name, hit.block.normal.y);
        }
        IgnoreActorFilter filter;
        filter.ignored = body.actor;
        PxRaycastBuffer below;
        const PxQueryFilterData filterData(PxQueryFlag::eSTATIC | PxQueryFlag::eDYNAMIC | PxQueryFlag::ePREFILTER);
        const bool foundBelow = scene->raycast(origin, PxVec3(0.0f, -1.0f, 0.0f), 100.0f, below, PxHitFlag::eDEFAULT, filterData, &filter);
        CHECK(foundBelow && Near(below.block.position.y, body.floor, 0.002f), "%s: ray to the ground below", body.name);
    }
    {
        PxRaycastBuffer hit;
        CHECK(!scene->raycast(PxVec3(0.0f, 20.0f, 0.0f), PxVec3(0.0f, 1.0f, 0.0f), 100.0f, hit), "ray into the sky hit something");
        CHECK(scene->raycast(PxVec3(-7.0f, 5.0f, 7.0f), PxVec3(0.0f, -1.0f, 0.0f), 10.0f, hit) && hit.block.actor == meshActor
            && Near(hit.block.distance, 4.5f, 0.001f) && hit.block.faceIndex < floorMesh->getNbTriangles(), "ray on the triangle mesh");
    }

    // Overlaps and a sweep
    {
        const PxVec3 position = bodies[1].actor->getGlobalPose().p;
        PxOverlapHit touches[16];
        PxOverlapBuffer overlap(touches, 16);
        scene->overlap(PxSphereGeometry(0.75f), PxTransform(position), overlap);
        bool foundBox = false, foundFloor = false;
        for (PxU32 i = 0; i < overlap.getNbAnyHits(); i++) {
            foundBox |= overlap.getAnyHit(i).actor == bodies[1].actor;
            foundFloor |= overlap.getAnyHit(i).actor == meshActor;
        }
        CHECK(foundBox && foundFloor, "overlap: box %d, floor %d", foundBox, foundFloor);

        PxOverlapBuffer nothing(touches, 16);
        CHECK(!scene->overlap(PxBoxGeometry(1.0f, 1.0f, 1.0f), PxTransform(PxVec3(0.0f, 50.0f, 0.0f)), nothing), "overlap in empty space");

        PxSweepBuffer sweep;
        const bool swept = scene->sweep(PxCapsuleGeometry(0.2f, 0.3f), PxTransform(PxVec3(40.0f, 10.0f, 5.0f)), PxVec3(0.0f, -1.0f, 0.0f), 50.0f, sweep);
        CHECK(swept && sweep.block.actor == fieldActor && Near(sweep.block.distance, 8.8f, 0.01f), "sweep distance %f", swept ? sweep.block.distance : -1.0f);
    }

    // An exception thrown and caught in the program while PhysX is loaded
    bool caught = false;
    try {
        throw std::runtime_error("test");
    } catch (const std::exception&) {
        caught = true;
    }
    CHECK(caught, "exceptions");

    drive->release();
    hinge->release();
    controllers->release();
    scene->release();
    dispatcher->release();
    convexMesh->release();
    smallConvexMesh->release();
    floorMesh->release();
    heightField->release();
    return result;
}

// Writes a body to a binary blob and reads it back. The blob header holds the platform tag.
static void RunSerialization() {
    PxSerializationRegistry* registry = PxSerialization::createSerializationRegistry(*g_physics);
    PxCollection* collection = PxCreateCollection();
    PxRigidDynamic* body = PxCreateDynamic(*g_physics, PxTransform(PxVec3(1.0f, 2.0f, 3.0f)), PxSphereGeometry(0.5f), *g_material, 1.0f);
    collection->add(*body);
    PxSerialization::complete(*collection, *registry);
    PxDefaultMemoryOutputStream stream;
    CHECK(PxSerialization::serializeCollectionToBinary(stream, *collection, *registry), "serialize");

    std::vector<unsigned char> storage(stream.getSize() + PX_SERIAL_FILE_ALIGN);
    void* aligned = reinterpret_cast<void*>((reinterpret_cast<size_t>(storage.data()) + PX_SERIAL_FILE_ALIGN - 1) & ~size_t(PX_SERIAL_FILE_ALIGN - 1));
    std::memcpy(aligned, stream.getData(), stream.getSize());
    PxCollection* loaded = PxSerialization::createCollectionFromBinary(aligned, *registry);
    CHECK(loaded && loaded->getNbObjects() == collection->getNbObjects(), "deserialize");
    if (loaded) {
        for (PxU32 i = 0; i < loaded->getNbObjects(); i++) {
            if (PxRigidDynamic* copy = loaded->getObject(i).is<PxRigidDynamic>()) {
                CHECK(copy->getGlobalPose().p == PxVec3(1.0f, 2.0f, 3.0f), "pose after deserialize");
            }
        }
        PxCollectionExt::releaseObjects(*loaded);
        loaded->release();
    }
    collection->release();
    body->release();
    registry->release();
}

// 800 boxes falling into a walled pit: checks many contacts on several threads and gives a time
static void RunPile(PxSolverType::Enum solver, const char* name) {
    PxDefaultCpuDispatcher* dispatcher = PxDefaultCpuDispatcherCreate(2);
    PxScene* scene = CreateScene(dispatcher, solver, nullptr);
    scene->addActor(*PxCreatePlane(*g_physics, PxPlane(0.0f, 1.0f, 0.0f, 0.0f), *g_material));
    for (int side = 0; side < 4; side++) {
        const PxVec3 direction = side == 0 ? PxVec3(1, 0, 0) : side == 1 ? PxVec3(-1, 0, 0) : side == 2 ? PxVec3(0, 0, 1) : PxVec3(0, 0, -1);
        scene->addActor(*PxCreatePlane(*g_physics, PxPlane(direction, 6.0f), *g_material));
    }
    std::vector<PxRigidDynamic*> boxes;
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 10; x++) {
            for (int z = 0; z < 10; z++) {
                const PxTransform pose(PxVec3(float(x) - 4.5f + 0.03f * float(y % 3), 1.0f + 1.1f * float(y), float(z) - 4.5f), PxQuat(0.2f * float(x + y + z), PxVec3(0.0f, 1.0f, 0.0f)));
                PxRigidDynamic* box = PxCreateDynamic(*g_physics, pose, PxBoxGeometry(0.35f, 0.35f, 0.35f), *g_material, 10.0f);
                scene->addActor(*box);
                boxes.push_back(box);
            }
        }
    }
    const auto start = std::chrono::steady_clock::now();
    for (int step = 0; step < 300; step++) {
        scene->simulate(1.0f / 60.0f);
        CHECK(scene->fetchResults(true), "pile step %d", step);
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    int outside = 0;
    float lowest = 1e9f, fastest = 0.0f;
    for (PxRigidDynamic* box : boxes) {
        const PxVec3 p = box->getGlobalPose().p;
        if (!p.isFinite() || p.y < 0.3f || PxAbs(p.x) > 6.0f || PxAbs(p.z) > 6.0f) outside++;
        lowest = PxMin(lowest, p.y);
        fastest = PxMax(fastest, box->getLinearVelocity().magnitude());
    }
    std::printf("  pile of %zu boxes, %s: %.3f ms per step, lowest centre %.4f (0.35), fastest %.3f m/s\n", boxes.size(), name, ms / 300.0, lowest, fastest);
    CHECK(outside == 0, "%d boxes left the pit", outside);
    scene->release();
    dispatcher->release();
}

int main() {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::printf("PhysX %d.%d.%d, %s, %s vector math, GPU support %d, C++ %ld\n",
        PX_PHYSICS_VERSION_MAJOR, PX_PHYSICS_VERSION_MINOR, PX_PHYSICS_VERSION_BUGFIX,
        PX_OSX ? (PX_A64 ? "macOS arm64" : "macOS x86_64") : (PX_A64 ? "Linux arm64" : "Linux x86_64"),
        COMPILE_VECTOR_INTRINSICS ? (PX_NEON ? "NEON" : "SSE2") : "scalar", int(PX_SUPPORT_GPU_PHYSX), long(__cplusplus));

    g_foundation = PxCreateFoundation(PX_PHYSICS_VERSION, g_allocator, g_errors);
    if (!g_foundation) { std::printf("PxCreateFoundation failed\n"); return 1; }

    // As in the game with its debugger switch on. Nothing listens on the port, so connect() must fail cleanly.
    PxPvd* pvd = PxCreatePvd(*g_foundation);
    PxPvdTransport* transport = PxDefaultPvdSocketTransportCreate("127.0.0.1", 5425, 10);
    CHECK(pvd && transport, "PVD objects");
    pvd->connect(*transport, PxPvdInstrumentationFlag::eALL);

    g_physics = PxCreatePhysics(PX_PHYSICS_VERSION, *g_foundation, PxTolerancesScale(), true, pvd);
    if (!g_physics) { std::printf("PxCreatePhysics failed\n"); return 1; }
    CHECK(PxInitExtensions(*g_physics, pvd), "PxInitExtensions");
    g_material = g_physics->createMaterial(0.6f, 0.6f, 0.1f);

    std::printf("World, TGS solver, 2 threads\n");
    const WorldResult first = RunWorld(PxSolverType::eTGS, 2, true);
    std::printf("World, PGS solver, 4 threads\n");
    RunWorld(PxSolverType::ePGS, 4, true);
    std::printf("World, TGS solver, 2 threads, second run\n");
    const WorldResult second = RunWorld(PxSolverType::eTGS, 2, false);
    std::printf("  result hash %016llx / %016llx\n", (unsigned long long)first.hash, (unsigned long long)second.hash);
    CHECK(first.hash == second.hash, "two identical runs differ");

    std::printf("Serialization\n");
    RunSerialization();

    std::printf("Pile\n");
    RunPile(PxSolverType::eTGS, "TGS");
    RunPile(PxSolverType::ePGS, "PGS");

    PxCloseExtensions();
    g_material->release();
    g_physics->release();
    pvd->release();
    transport->release();
    g_foundation->release();

    CHECK(g_errors.count == 0, "%d PhysX messages", g_errors.count);
    std::printf("%d checks, %d failed\n%s\n", g_checks, g_failures, g_failures ? "FAILED" : "PASSED");
    return g_failures ? 1 : 0;
}
