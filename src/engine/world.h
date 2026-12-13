#pragma once

#include "core/math.h"
#include "core/object.h"
#include "engine/collision_hash.h"
#include "engine/decal.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace dx {
    class ULevel;
    class UModel;

    struct CheckResult {
        UObject* actor = nullptr;
        Vector location;
        Vector normal;
        float time = 1.0f;
        int32_t item = -1;
        UObject* material = nullptr;
    };

    constexpr uint32_t TRACE_Pawns = 0x01;
    constexpr uint32_t TRACE_Movers = 0x02;
    constexpr uint32_t TRACE_Level = 0x04;
    constexpr uint32_t TRACE_ZoneChanging = 0x08;
    constexpr uint32_t TRACE_Others = 0x10;
    constexpr uint32_t TRACE_OnlyProjActor = 0x20;
    constexpr uint32_t TRACE_Blocking = 0x40;
    constexpr uint32_t TRACE_LevelGeometry = 0x80;
    constexpr uint32_t TRACE_ShadowCast = 0x100;
    constexpr uint32_t TRACE_StopAtFirstHit = 0x200;
    constexpr uint32_t TRACE_World = TRACE_Movers | TRACE_Level | TRACE_LevelGeometry;
    constexpr uint32_t TRACE_AllColliding = TRACE_Pawns | TRACE_Movers | TRACE_Level | TRACE_Others | TRACE_LevelGeometry;

    struct TravelValue {
        UProperty* property = nullptr;
        int32_t index = 0;
        std::vector<uint8_t> data;
    };

    struct TravelActor {
        UClass* cls = nullptr;
        UObject* original = nullptr;
        bool isPlayer = false;
        std::vector<TravelValue> values;
    };

    class World {
    public:
        World();
        ~World();
        World(const World&) = delete;
        World& operator=(const World&) = delete;

        static World* current;
#ifdef __ANDROID__
        static inline bool useBasedActorIndex = true;
        static inline bool indexAllActors = false;
        static inline bool indexRadiusActors = false;
        static inline bool reuseBasedActorIndex = true;
        static inline bool useCyclePawnIndex = true;
#else
        static inline bool useBasedActorIndex = false;
        static inline bool reuseBasedActorIndex = false;
        static inline bool useCyclePawnIndex = false;
#endif

        bool loadMap(const std::string& url);
        std::vector<TravelActor> collectTravel();
        std::string travelString(UObject* player) const;
        std::vector<std::pair<std::string, std::string>> arrivalTravelInfo;
        bool replaceTravelInfo = false;
        static void releaseTravel(std::vector<TravelActor>& travel);
        std::vector<UObject*> applyTravel(UObject* player);
        void tick(float deltaSeconds);
        bool calcView(Vector& location, Rotator& rotation, float& fov);
        UObject* player() const;

        UObject* spawn(UClass* cls, UObject* owner, Name tag, const Vector& location, const Rotator& rotation, UObject* templateActor, bool noCollisionFail, UObject* instigator = nullptr);
        bool destroy(UObject* actor);
        bool inStasis(UObject* actor);

        bool findSpot(const Vector& extent, Vector& location, bool checkActors, bool assumeFit);
        bool pointCheck(CheckResult& hit, const Vector& location, const Vector& extent, UObject* source, bool checkActors);
        bool lineCheck(CheckResult& hit, const Vector& start, const Vector& end, const Vector& extent, UObject* source, uint32_t flags);
        std::vector<CheckResult> multiLineCheck(const Vector& start, const Vector& end, const Vector& extent, UObject* source, uint32_t flags, uint8_t nodeFlags = 0);
        void multiLineCheckInto(const Vector& start, const Vector& end, const Vector& extent, UObject* source, uint32_t flags, std::vector<CheckResult>& hits, uint8_t nodeFlags = 0);
        bool bspLineCheck(CheckResult& hit, const Vector& start, const Vector& end, const Vector& extent, uint8_t nodeFlags = 0);
        bool fastLineCheck(const Vector& end, const Vector& start);
        bool encroaches(UObject* actor, const Vector& location, bool touchNotify = false);
        bool moveActor(UObject* actor, const Vector& delta, const Rotator& rotation, CheckResult& hit, bool test, bool ignorePawns, bool ignoreBases, bool noFail);
        bool farMoveActor(UObject* actor, const Vector& location, bool test, bool noCheck);
        void setLocationZone(UObject* actor, const Vector& location, bool test = false);
        UObject* zoneAt(const Vector& location, int32_t* leaf, uint8_t* zoneNumber);
        int32_t pointLeaf(const Vector& location);
        std::shared_ptr<const std::vector<UObject*>> liveActors();
        UObject* nextCycledPawn(size_t& slot, size_t& limit, size_t& scanned);
        UObject* nextCycledActor(const UClass* cls, size_t& slot, size_t& limit, size_t& scanned);

        bool tickActor(UObject* actor, float deltaSeconds);
        void tickPawnSenses(UObject* pawn, float deltaSeconds);
        void aiEvents();
        void cleanupDestroyed();
        static inline bool singleScrub = false;
        static inline bool quadScrub = false;
        static inline bool shortScrub = false;
        static inline bool parallelScrub = false;
        static inline bool parallelDestroy = false;
#ifdef __ANDROID__
        static inline bool liveRuntimeScrub = false;
        static inline bool proveDestroyRelations = false;
        static inline bool blockDestroyRelations = false;
        static inline bool trackDestroyRelations = false;
        static inline bool skipUnreferencedScrub = false;
        static inline bool filterImmortalRefs = false;
        static inline bool fastDecalAndClean = false;
#endif
        static inline bool fastTick = false;

        ULevel* level = nullptr;
        UObject* levelInfo = nullptr;
        UObject* gameInfo = nullptr;
        UObject* localPlayer = nullptr;
        UObject* viewport = nullptr;
        std::vector<UObject*> actors;
        CollisionHash collisionHash;
        bool collisionPreSynced = false;
        void preSyncCollisionHash()
        {
            collisionHash.sync(actors, firstDynamicActor);
            collisionPreSynced = true;
        }
        DecalRegistry decals;
        uint64_t actorsVersion = 0;
        uint64_t moverActorsVersion = 0;
        float timeSeconds = 0;
        float pendingSeconds = 0;
        double realTime = 0;
        uint32_t frame = 0;
        Vector cachedPlayerLoc {};
        bool hasCachedPlayerLoc = false;
        std::string url;
        std::string travelUrl;
        int32_t travelType = -1;
        bool travelPending = false;
        bool travelItems = false;
        std::vector<TravelActor> incomingTravel;
        bool paused = false;
        bool pendingCleanup = false;
        std::vector<UObject*> destroyedActors;
        uint32_t tickParity = 0;
        size_t firstDynamicActor = 0;
        bool inTick = false;
        std::vector<UObject*> newlySpawned;
        size_t runtimeStart = 0;
        std::function<void(UObject*, float)> inputHook;
        // Both scans must finish before returning to the simulation.
        std::function<void(std::function<void()>, std::function<void()>)> runScrubPair;
        float profSyncMs = 0;
        float profActorMs = 0;
        float profAiMs = 0;
        float profCleanupMs = 0;
        int profTickedCount = 0;
        float profTickPlayerVmMs = 0;
        bool profDetail = false;
        float profTickActorVmMs = 0;
        int profTickVmCount = 0;
        int profBasedIndexBuilds = 0;
        int profBasedIndexReuses = 0;
        float profTickTopMs = 0;
        const char* profTickTopClass = "";
        float profTickPhysMs = 0;
        std::unordered_map<UClass*, std::pair<float, int>> profClassStats;

    private:
        friend void setBase(UObject* a, UObject* newBase, bool notify);

#ifdef __ANDROID__
        std::vector<UObject*> liveRuntimeObjects;
        size_t runtimeScrubEnd = 0;
#endif
        uint64_t baseRelationsVersion = 0;
        uint64_t basedActorIndexVersion = 0;
        uint32_t basedActorIndexFrame = 0;
        std::shared_ptr<const std::vector<UObject*>> basedActorSnapshot;
        struct BasedActorEntry {
            UObject* const* baseSlot;
            UObject* base;
        };
        std::vector<BasedActorEntry> basedActorEntries;
        std::unordered_map<UObject*, std::vector<size_t>> basedActorIndices;
        std::vector<size_t> basedIndexScratch;
        std::shared_ptr<const std::vector<UObject*>> liveActorsCache;
        uint64_t liveActorsVersion = 0;
        uint64_t liveActorsDestroys = 0;
        uint64_t actorDestroySeq = 0;
        std::unordered_map<const UClass*, std::vector<size_t>> cycleClassSlots;
        uint64_t cycleClassVersion = ~uint64_t{0};

    };

    namespace engine {
        void initialize(const std::string& gameRoot, const std::filesystem::path& systemIni = {}, const std::filesystem::path& userIni = {});
        void initializeCore(const std::string& gameRoot, const std::filesystem::path& systemIni = {}, const std::filesystem::path& userIni = {});
        void registerEngineNatives();
        void registerDeusExNatives();
        void registerTnmNatives();
    }
}
