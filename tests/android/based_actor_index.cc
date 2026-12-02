#include "core/objects.h"
#include "core/vm.h"
#include "engine/actor.h"
#include "engine/props_engine.h"
#include "engine/world.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string_view>

namespace {
    const char* testDirectory = nullptr;

    struct SupportChange {
        dx::UObject* platform;
        dx::UObject* player;
        dx::UObject* detach;
        dx::UObject* attach;
        int calls = 0;
    };

    SupportChange* pendingChange = nullptr;

    void changeSupportOnZoneChange(dx::UObject* self, dx::Frame& stack, void*)
    {
        dx::vm::get<dx::UObject*>(stack);
        dx::vm::finish(stack);
        if (pendingChange && self == pendingChange->player && pendingChange->calls++ == 0) {
            dx::setBase(pendingChange->detach, nullptr, false);
            dx::setBase(pendingChange->attach, pendingChange->platform, false);
        }
    }

    void makeNonColliding(dx::World& world, dx::UObject* actor)
    {
        dx::actor::bCollideWorld(actor) = 0;
        dx::actor::bCollideActors(actor) = 0;
        dx::actor::bBlockActors(actor) = 0;
        dx::actor::bBlockPlayers(actor) = 0;
        world.collisionHash.update(actor);
    }

    bool movedBy(dx::UObject* actor, const dx::Vector& start, const dx::Vector& delta)
    {
        return (dx::actor::Location(actor) - start - delta).sizeSquared() < 0.0001f;
    }

    bool verifySupportDuringTick(dx::World& world)
    {
        dx::UObject* player = world.player();
        auto mover = std::find_if(world.actors.begin(), world.actors.end(), [](dx::UObject* actor) {
            return actor && !actor->destroyed && actor->hasClassBit(dx::CLS_Mover)
                && !dx::actor::bStatic(actor) && dx::actor::bMovable(actor);
        });
        dx::UClass* crateClass = dx::objects::findClass("DeusEx.BoxSmall");
        if (!player || mover == world.actors.end() || !crateClass) {
            std::fputs("Missing island player, movable platform, or crate class\n", stderr);
            return false;
        }
        dx::UObject* platform = *mover;
        const dx::Vector playerStart = dx::actor::Location(player);
        dx::UObject* leaving = world.spawn(crateClass, nullptr, dx::Name(), playerStart + dx::Vector{0, 0, 200}, {}, nullptr, true);
        dx::UObject* joining = world.spawn(crateClass, nullptr, dx::Name(), playerStart + dx::Vector{0, 0, 300}, {}, nullptr, true);
        if (!leaving || !joining) {
            std::fputs("Could not spawn the support-change fixtures\n", stderr);
            return false;
        }
        for (dx::UObject* actor : {platform, player, leaving, joining}) {
            makeNonColliding(world, actor);
        }
        bool checked = false;
        bool firstMoveOk = false;
        bool nextMoveOk = false;
        int callbackCalls = 0;
        world.inputHook = [&](dx::UObject* actor, float deltaSeconds) {
            if (checked || actor != player || deltaSeconds <= 0.0f || !world.inTick) {
                return;
            }
            checked = true;
            dx::UFunction* zoneChange = dx::vm::findEvent(player, dx::Name("ZoneChange"));
            if (!zoneChange) {
                std::fputs("Player has no ZoneChange event\n", stderr);
                return;
            }
            dx::objects::ensureLoaded(zoneChange);
            zoneChange->link();
            dx::setBase(player, platform, false);
            dx::setBase(leaving, platform, false);
            dx::setBase(joining, nullptr, false);
            const dx::Vector step{24.0f, 0.0f, 0.0f};
            const dx::Vector initialPlatform = dx::actor::Location(platform);
            const dx::Vector initialPlayer = dx::actor::Location(player);
            const dx::Vector initialLeaving = dx::actor::Location(leaving);
            const dx::Vector initialJoining = dx::actor::Location(joining);
            const dx::Rotator rotation = dx::actor::Rotation(platform);

            // Force a real movement callback on the first rider, before the
            // two newly spawned actors in the world's original actor order.
            SupportChange change{platform, player, leaving, joining};
            pendingChange = &change;
            const auto oldFlags = zoneChange->functionFlags;
            const auto oldNative = zoneChange->native;
            const bool oldNoop = zoneChange->isNoop;
            zoneChange->functionFlags |= dx::FUNC_Native;
            zoneChange->native = changeSupportOnZoneChange;
            zoneChange->isNoop = false;
            dx::region(player).zone = nullptr;
            dx::CheckResult hit;
            const bool moved = world.moveActor(platform, step, rotation, hit, false, false, false, true);
            zoneChange->functionFlags = oldFlags;
            zoneChange->native = oldNative;
            zoneChange->isNoop = oldNoop;
            pendingChange = nullptr;
            callbackCalls = change.calls;

            firstMoveOk = moved && movedBy(platform, initialPlatform, step)
                && movedBy(player, initialPlayer, step) && dx::actor::Base(player) == platform
                && movedBy(leaving, initialLeaving, {}) && dx::actor::Base(leaving) == nullptr
                && movedBy(joining, initialJoining, step) && dx::actor::Base(joining) == platform;

            // A second move in the same tick must see the updated relations.
            nextMoveOk = world.moveActor(platform, step, rotation, hit, false, false, false, true)
                && movedBy(player, initialPlayer, step * 2.0f)
                && movedBy(joining, initialJoining, step * 2.0f)
                && movedBy(leaving, initialLeaving, {});
        };
        world.tick(1.0f / 30.0f);
        world.inputHook = {};
        const bool passed = checked && callbackCalls == 1 && firstMoveOk && nextMoveOk;
        std::printf("index=%d reuse=%d tick=%d callback_calls=%d carried_and_rebased=%d next_move=%d result=%s\n",
            dx::World::useBasedActorIndex, dx::World::reuseBasedActorIndex, checked, callbackCalls, firstMoveOk, nextMoveOk,
            passed ? "PASS" : "FAIL");
        if (!passed) {
            return false;
        }

        // Keep the real input/tick path, but leave the unrelated island actors
        // idle so they cannot invalidate the index between fixture moves.
        world.firstDynamicActor = static_cast<size_t>(std::find(world.actors.begin(), world.actors.end(), player) - world.actors.begin());
        dx::actor::Physics(player) = dx::PHYS_None;
        dx::actor::Physics(leaving) = dx::PHYS_None;
        dx::actor::Physics(joining) = dx::PHYS_None;
        dx::setBase(player, nullptr, false);
        dx::setBase(leaving, nullptr, false);
        dx::setBase(joining, platform, false);

        const dx::Vector step{24.0f, 0.0f, 0.0f};
        auto moveOnNextTick = [&](dx::UObject* rider, dx::UObject* stationary, dx::UObject* newRider = nullptr) {
            bool moveOk = false;
            world.inputHook = [&](dx::UObject* actor, float deltaSeconds) {
                if (actor != player || deltaSeconds <= 0.0f || !world.inTick) {
                    return;
                }
                const dx::Vector riderStart = dx::actor::Location(rider);
                const dx::Vector stationaryStart = dx::actor::Location(stationary);
                const dx::Vector newStart = newRider ? dx::actor::Location(newRider) : dx::Vector{};
                dx::CheckResult hit;
                moveOk = world.moveActor(platform, step, dx::actor::Rotation(platform), hit, false, false, false, true)
                    && movedBy(rider, riderStart, step) && movedBy(stationary, stationaryStart, {})
                    && (!newRider || movedBy(newRider, newStart, step));
            };
            world.tick(1.0f / 30.0f);
            world.inputHook = {};
            return moveOk;
        };

        const bool seeded = moveOnNextTick(joining, leaving);
        const bool stable = moveOnNextTick(joining, leaving);
        const bool reused = world.profBasedIndexReuses > 0;
        // Exercise a write with no version bump, as a reflected property write can.
        dx::actor::Base(joining) = nullptr;
        dx::actor::Base(leaving) = platform;
        const bool directChange = moveOnNextTick(leaving, joining);
        const bool directRebuilt = world.profBasedIndexBuilds > 0;
        dx::setBase(leaving, nullptr, false);
        dx::setBase(joining, platform, false);
        const bool trackedChange = moveOnNextTick(joining, leaving);

        // A template copies Base before inserting the new actor in the world.
        // Check snapshot invalidation without calling setBase on the new actor.
        dx::UObject* spawned = world.spawn(crateClass, nullptr, dx::Name(), playerStart + dx::Vector{0, 0, 400}, {}, joining, true);
        bool spawnOk = false;
        bool destroyOk = false;
        if (spawned) {
            makeNonColliding(world, spawned);
            spawnOk = dx::actor::Base(spawned) == platform && moveOnNextTick(joining, leaving, spawned);
            // Leave the relationship version alone and invalidate through the list.
            dx::actor::Base(spawned) = nullptr;
            destroyOk = world.destroy(spawned) && moveOnNextTick(joining, leaving);
            if (dx::World::useBasedActorIndex) {
                destroyOk = destroyOk && world.profBasedIndexBuilds > 0;
            }
        }
        const bool acrossTicks = seeded && stable && directChange && trackedChange && spawnOk && destroyOk
            && reused == dx::World::reuseBasedActorIndex && (!dx::World::useBasedActorIndex || directRebuilt);
        std::printf("seeded=%d stable=%d reused=%d direct_change=%d direct_rebuild=%d tracked_change=%d spawn=%d destroy=%d result=%s\n",
            seeded, stable, reused, directChange, directRebuilt, trackedChange, spawnOk, destroyOk, acrossTicks ? "PASS" : "FAIL");
        return acrossTicks;
    }
}

// The command-line probe has no Android Activity or JNI context. Route the
// engine's SDL path lookup to the temporary directory provided by the runner.
extern "C" const char* SDL_GetAndroidExternalStoragePath()
{
    return testDirectory;
}

int main(int argc, char** argv)
{
    if (argc != 4 || std::string_view(argv[3]).size() != 1 || std::string_view("012").find(argv[3]) == std::string_view::npos) {
        std::fputs("Usage: based_actor_index GAME_ROOT TEST_DIRECTORY 0|1|2\n", stderr);
        return 2;
    }
    testDirectory = argv[2];
    const std::filesystem::path work(testDirectory);
    dx::engine::initialize(argv[1], work / "BasedActorTestSystem.ini", work / "BasedActorTestUser.ini");
    dx::World::useBasedActorIndex = argv[3][0] != '0';
    dx::World::reuseBasedActorIndex = argv[3][0] == '2';
    dx::World world;
    if (!world.loadMap("01_NYC_UNATCOIsland")) {
        std::fputs("Could not load 01_NYC_UNATCOIsland\n", stderr);
        return 1;
    }
    return verifySupportDuringTick(world) ? 0 : 1;
}
