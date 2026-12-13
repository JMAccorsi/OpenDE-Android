#include "core/prof_clock.h"
#include "engine/world.h"

#include "audio/audio.h"
#include "core/config.h"
#include "core/objects.h"
#include "core/vm.h"
#include "deusex/deusex.h"
#include "engine/ai.h"
#include "engine/actor.h"
#include "engine/anim.h"
#include "engine/latent.h"
#include "engine/props_deusex.h"
#include "engine/resources.h"
#include "engine/savegame.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <unordered_map>
#include <unordered_set>

#include <unistd.h>

namespace dx {
    World* World::current = nullptr;

    namespace {
        EngineClasses classesInstance;

        struct ParsedUrl {
            std::string map;
            std::string portal;
            std::vector<std::string> options;
        };

        ParsedUrl parseUrl(const std::string& text)
        {
            ParsedUrl url;
            std::string rest = text;
            size_t hash = rest.find('#');
            if (hash != std::string::npos) {
                size_t end = rest.find('?', hash);
                url.portal = rest.substr(hash + 1, end == std::string::npos ? std::string::npos : end - hash - 1);
                rest.erase(hash, end == std::string::npos ? std::string::npos : end - hash);
            }
            size_t question = rest.find('?');
            url.map = rest.substr(0, question);
            while (question != std::string::npos) {
                size_t next = rest.find('?', question + 1);
                url.options.push_back(rest.substr(question + 1, next == std::string::npos ? std::string::npos : next - question - 1));
                question = next;
            }
            size_t dot = url.map.rfind('.');
            if (dot != std::string::npos) {
                url.map = url.map.substr(0, dot);
            }
            size_t slash = url.map.find_last_of("/\\");
            if (slash != std::string::npos) {
                url.map = url.map.substr(slash + 1);
            }
            return url;
        }

        std::string option(const ParsedUrl& url, std::string_view key)
        {
            for (const std::string& item : url.options) {
                size_t equals = item.find('=');
                std::string itemKey = item.substr(0, equals);
                if (iequals(itemKey, key)) {
                    return equals == std::string::npos ? std::string() : item.substr(equals + 1);
                }
            }
            return {};
        }

        std::string optionsString(const ParsedUrl& url)
        {
            std::string result;
            for (const std::string& item : url.options) {
                result += "?" + item;
            }
            return result;
        }

        bool isImmortalRefProperty(const UProperty* property)
        {
            if (property->metaClass != nullptr) {
                return true;
            }
            if (!property->objectClass) {
                return false;
            }
            static UClass* immortal[9] = {};
            static bool resolved = false;
            if (!resolved) {
                immortal[0] = objects::findClass("Core.Class");
                immortal[1] = objects::findClass("Engine.Texture");
                immortal[2] = objects::findClass("Engine.Sound");
                immortal[3] = objects::findClass("Engine.Mesh");
                immortal[4] = objects::findClass("Engine.Model");
                immortal[5] = objects::findClass("Engine.Font");
                immortal[6] = objects::findClass("Engine.Music");
                immortal[7] = objects::findClass("Engine.Palette");
                immortal[8] = objects::findClass("Engine.Level");
                resolved = true;
            }
            for (UClass* cls : immortal) {
                if (cls && property->objectClass->isChildOf(cls)) {
                    return true;
                }
            }
            return false;
        }

        std::unordered_map<UClass*, std::vector<size_t>>& referenceOffsets(bool filterImmortal)
        {
            static std::unordered_map<UClass*, std::vector<size_t>> table[2];
            return table[filterImmortal ? 1 : 0];
        }

        const std::vector<size_t>& objectReferences(UClass* cls, bool filterImmortal = false)
        {
            auto& table = referenceOffsets(filterImmortal);
            auto it = table.find(cls);
            if (it != table.end()) {
                return it->second;
            }
            std::vector<size_t> offsets;
            for (UProperty* property : cls->properties) {
                if (property->type != PropType::Object) {
                    continue;
                }
                if (property->name == Name("Outer") || property->name == Name("Class")) {
                    continue;
                }
                if (filterImmortal && isImmortalRefProperty(property)) {
                    continue;
                }
                for (int32_t i = 0; i < property->arrayDim; i++) {
                    offsets.push_back(property->offset + static_cast<size_t>(i) * property->elementSize());
                }
            }
            return table.emplace(cls, std::move(offsets)).first->second;
        }

        struct ScrubLayout {
            std::vector<size_t> singles;
            std::vector<size_t> quads;
            std::vector<size_t> pairs;
            std::vector<size_t> triples;
        };

        const ScrubLayout& scrubLayout(UClass* cls, bool shortRuns, bool filterImmortal)
        {
            const size_t cacheIdx = (shortRuns ? 1u : 0u) | (filterImmortal ? 2u : 0u);
            if (const auto* cached = static_cast<const ScrubLayout*>(cls->scrubLayoutCache[cacheIdx])) {
                return *cached;
            }
            // Options may change after a class has already been visited.
            static std::unordered_map<UClass*, ScrubLayout> layouts[4];
            auto [entry, inserted] = layouts[cacheIdx].try_emplace(cls);
            if (inserted) {
                auto offsets = objectReferences(cls, filterImmortal);
                std::sort(offsets.begin(), offsets.end());
                for (size_t i = 0; i < offsets.size();) {
                    const size_t offset = offsets[i];
                    size_t count = 1;
                    while (count < 4 && count < offsets.size() - i && offsets[i + count] == offset + count * sizeof(UObject*)) {
                        ++count;
                    }
                    if (count == 4) {
                        entry->second.quads.push_back(offset);
                    } else if (shortRuns && count == 3) {
                        entry->second.triples.push_back(offset);
                    } else if (shortRuns && count == 2) {
                        entry->second.pairs.push_back(offset);
                    } else {
                        entry->second.singles.push_back(offset);
                        count = 1;
                    }
                    i += count;
                }
            }
            cls->scrubLayoutCache[cacheIdx] = &entry->second;
            return entry->second;
        }

        template<size_t Count>
        void scrubReferenceRuns(uint8_t* data, const std::vector<size_t>& offsets)
        {
            for (size_t offset : offsets) {
                UObject* refs[Count];
                std::memcpy(refs, data + offset, sizeof(refs));
                uintptr_t any = 0;
                for (UObject* ref : refs) any |= reinterpret_cast<uintptr_t>(ref);
                if (!any) {
                    continue;
                }
                for (size_t i = 0; i < Count; ++i) {
                    if (refs[i] && refs[i]->destroyed) {
                        *reinterpret_cast<UObject**>(data + offset + i * sizeof(UObject*)) = nullptr;
                    }
                }
            }
        }

        void scrubPackedReferences(uint8_t* data, const ScrubLayout& layout, bool shortRuns)
        {
            scrubReferenceRuns<4>(data, layout.quads);
            if (shortRuns) {
                scrubReferenceRuns<2>(data, layout.pairs);
                scrubReferenceRuns<3>(data, layout.triples);
            }
            for (size_t offset : layout.singles) {
                UObject*& ref = *reinterpret_cast<UObject**>(data + offset);
                if (ref && ref->destroyed) ref = nullptr;
            }
        }
    }

    EngineClasses& engineClasses()
    {
        return classesInstance;
    }

    void bindEngineClasses()
    {
        EngineClasses& c = classesInstance;
        c.actor = objects::findClass("Engine.Actor");
        c.pawn = objects::findClass("Engine.Pawn");
        c.playerPawn = objects::findClass("Engine.PlayerPawn");
        c.decoration = objects::findClass("Engine.Decoration");
        c.inventory = objects::findClass("Engine.Inventory");
        c.weapon = objects::findClass("Engine.Weapon");
        c.projectile = objects::findClass("Engine.Projectile");
        c.mover = objects::findClass("Engine.Mover");
        c.brush = objects::findClass("Engine.Brush");
        c.levelInfo = objects::findClass("Engine.LevelInfo");
        c.zoneInfo = objects::findClass("Engine.ZoneInfo");
        c.skyZoneInfo = objects::findClass("Engine.SkyZoneInfo");
        c.warpZoneInfo = objects::findClass("Engine.WarpZoneInfo");
        c.navigationPoint = objects::findClass("Engine.NavigationPoint");
        c.interpolationPoint = objects::findClass("Engine.InterpolationPoint");
        c.carcass = objects::findClass("Engine.Carcass");
        c.gameInfo = objects::findClass("Engine.GameInfo");
        c.camera = objects::findClass("Engine.Camera");
        c.light = objects::findClass("Engine.Light");
        c.viewport = objects::findClass("Engine.Viewport");
        if (!c.viewport) {
            c.viewport = objects::findClass("Engine.Player");
        }
        c.canvas = objects::findClass("Engine.Canvas");
        c.playerPawnExt = objects::findClass("Extension.PlayerPawnExt");
        c.scriptedPawn = objects::findClass("DeusEx.ScriptedPawn");
        c.deusExPlayer = objects::findClass("DeusEx.DeusExPlayer");
        objects::flushLoads();
    }

    UObject* playerPawnOf(UObject* a)
    {
        if (isPlayerPawn(a) && playerpawn::Player(a)) {
            return a;
        }
        return nullptr;
    }

    bool isBlockedBy(UObject* a, UObject* other)
    {
        World* world = World::current;
        if (world && other == world->levelInfo) {
            return actor::bCollideWorld(a) != 0;
        }
        bool aPlayer = playerPawnOf(a) != nullptr;
        bool otherPlayer = playerPawnOf(other) != nullptr;
        if (isBrush(other)) {
            return actor::bCollideWorld(a) && (aPlayer ? actor::bBlockPlayers(other) : actor::bBlockActors(other));
        }
        if (isBrush(a)) {
            return actor::bCollideWorld(other) && (otherPlayer ? actor::bBlockPlayers(a) : actor::bBlockActors(a));
        }
        bool aProjectile = a->isA(engineClasses().projectile);
        bool otherProjectile = other->isA(engineClasses().projectile);
        bool first = (aPlayer || aProjectile) ? actor::bBlockPlayers(other) != 0 : actor::bBlockActors(other) != 0;
        bool second = (otherPlayer || otherProjectile) ? actor::bBlockPlayers(a) != 0 : actor::bBlockActors(a) != 0;
        return first && second;
    }

    bool isBasedOn(UObject* a, UObject* other)
    {
        int guard = 0;
        for (UObject* test = a; test && guard < 64; test = actor::Base(test), guard++) {
            if (test == other) {
                return true;
            }
        }
        return false;
    }

    bool isOverlapping(UObject* a, UObject* other)
    {
        World* world = World::current;
        if (isBrush(a) || isBrush(other) || (world && other == world->levelInfo)) {
            return false;
        }
        Vector d = actor::Location(a) - actor::Location(other);
        float radius = actor::CollisionRadius(a) + actor::CollisionRadius(other);
        float height = actor::CollisionHeight(a) + actor::CollisionHeight(other);
        return d.x * d.x + d.y * d.y < radius * radius && d.z * d.z < height * height;
    }

    void setOwner(UObject* a, UObject* newOwner)
    {
        UObject* old = actor::Owner(a);
        if (old) {
            vm::Call(old, Name("LostChild")).obj(a).run();
        }
        actor::Owner(a) = newOwner;
        if (newOwner) {
            newOwner->destroyRelationMask |= 1;
            if (!World::fastDecalAndClean) {
                newOwner->everReferenced = true;
            }
            vm::Call(newOwner, Name("GainedChild")).obj(a).run();
        }
    }

    void setBase(UObject* a, UObject* newBase, bool notify)
    {
        int guard = 0;
        for (UObject* loop = newBase; loop && guard < 64; loop = actor::Base(loop), guard++) {
            if (loop == a) {
                return;
            }
        }
        UObject* base = actor::Base(a);
        if (newBase == base) {
            return;
        }
        UObject* level = World::current ? World::current->levelInfo : nullptr;
        if (base && base != level) {
            actor::StandingCount(base)--;
            vm::Call(base, Name("Detach")).obj(a).run();
        }
        actor::Base(a) = newBase;
        if (newBase) {
            newBase->everReferenced = true;
        }
        if (World* world = World::current; world && ((base && base != level) || (newBase && newBase != level))) {
            world->baseRelationsVersion++;
        }
        if (newBase && newBase != level) {
            actor::StandingCount(newBase)++;
            vm::Call(newBase, Name("Attach")).obj(a).run();
        }
        if (notify) {
            vm::event(a, Name("BaseChange"));
        }
    }

    namespace {
        bool touchTo(UObject* a, UObject* other)
        {
            int available = -1;
            for (int i = 0; i < 4; i++) {
                UObject* touching = actor::Touching(a, i);
                if (!touching) {
                    available = i;
                } else if (touching == other) {
                    return true;
                }
            }
            if (available == -1) {
                for (int i = 0; i < 4; i++) {
                    UObject* touching = actor::Touching(a, i);
                    if (touching && actor::Physics(touching) == PHYS_None) {
                        endTouch(a, touching, false);
                        available = i;
                    }
                }
            }
            if (available == -1 && isPawn(other)) {
                for (int i = 0; i < 4; i++) {
                    UObject* touching = actor::Touching(a, i);
                    if (touching && !isPawn(touching)) {
                        endTouch(a, touching, false);
                        available = i;
                        break;
                    }
                }
                if (available == -1 && pawn::bIsPlayer(other)) {
                    for (int i = 0; i < 4; i++) {
                        UObject* touching = actor::Touching(a, i);
                        if (touching && (!isPawn(touching) || !pawn::bIsPlayer(touching))) {
                            endTouch(a, touching, false);
                            available = i;
                            break;
                        }
                    }
                }
            }
            if (available >= 0) {
                actor::Touching(a, available) = other;
                if (!World::fastDecalAndClean) {
                    a->everReferenced = true;
                }
                if (other) {
                    other->destroyRelationMask |= 2;
                    if (!World::fastDecalAndClean) {
                        other->everReferenced = true;
                    }
                }
                vm::Call(a, Name("Touch")).obj(other).run();
                if (actor::Touching(a, available) != other) {
                    return false;
                }
            }
            return true;
        }
    }

    void beginTouch(UObject* a, UObject* other)
    {
        if (a == other || a->destroyed || other->destroyed) {
            return;
        }
        if (touchTo(a, other)) {
            touchTo(other, a);
        }
    }

    void endTouch(UObject* a, UObject* other, bool noNotifySelf)
    {
        for (int i = 0; i < 4; i++) {
            if (actor::Touching(a, i) == other) {
                actor::Touching(a, i) = nullptr;
                if (!noNotifySelf) {
                    vm::Call(a, Name("UnTouch")).obj(other).run();
                }
                break;
            }
        }
        for (int i = 0; i < 4; i++) {
            if (actor::Touching(other, i) == a) {
                actor::Touching(other, i) = nullptr;
                vm::Call(other, Name("UnTouch")).obj(a).run();
                break;
            }
        }
    }

    void setCollision(UObject* a, bool collideActors, bool blockActors, bool blockPlayers)
    {
        actor::bCollideActors(a) = collideActors ? 1 : 0;
        actor::bBlockActors(a) = blockActors ? 1 : 0;
        actor::bBlockPlayers(a) = blockPlayers ? 1 : 0;
        if (World::current) {
            World::current->collisionHash.update(a);
        }
    }

    void setPhysics(UObject* a, uint8_t newPhysics, UObject* newFloor)
    {
        if (actor::Physics(a) == newPhysics) {
            return;
        }
        actor::Physics(a) = newPhysics;
        if (newPhysics == PHYS_Walking || newPhysics == PHYS_None || newPhysics == PHYS_Rolling || newPhysics == PHYS_Rotating || newPhysics == PHYS_Spider) {
            if (newFloor) {
                if (actor::Base(a) != newFloor) {
                    setSupportBase(a, newFloor);
                }
            } else {
                findBase(a);
            }
        } else if (actor::Base(a)) {
            setBase(a, nullptr, true);
        }
        if (actor::Physics(a) == PHYS_None || actor::Physics(a) == PHYS_Rotating) {
            actor::Velocity(a) = {};
            actor::Acceleration(a) = {};
        }
    }

    void setSupportBase(UObject* a, UObject* newBase)
    {
        if (newBase) {
            vm::Call(newBase, Name("SupportActor")).obj(a).run();
        } else {
            setBase(a, nullptr, true);
        }
    }

    void findBase(UObject* a)
    {
        World* world = World::current;
        if (!world) {
            return;
        }
        CheckResult hit;
        Vector location = actor::Location(a);
        world->lineCheck(hit, location, location + Vector { 0, 0, -8 }, cylinderExtent(a), a, TRACE_AllColliding);
        if (actor::Base(a) != hit.actor && (!hit.actor || !isBasedOn(hit.actor, a))) {
            setSupportBase(a, hit.actor);
        }
    }

    World::World()
    {
        current = this;
    }

    World::~World()
    {
        if (current == this) {
            current = nullptr;
        }
    }

    UObject* World::player() const
    {
        return localPlayer;
    }

    bool World::loadMap(const std::string& mapUrl)
    {
        ParsedUrl parsed = parseUrl(mapUrl);
        std::vector<std::string> defaults;
        for (const auto& [key, value] : config::user().section("DefaultPlayer")) {
            if (option(parsed, key).empty() && std::none_of(parsed.options.begin(), parsed.options.end(), [&](const std::string& item) { return iequals(item.substr(0, item.find('=')), key); })) {
                defaults.push_back(key + "=" + value);
            }
        }
        parsed.options.insert(parsed.options.begin(), defaults.begin(), defaults.end());
        Linker* linker = savegame::takePendingLevel(parsed.map);
        bool restored = linker != nullptr;
        if (!linker) {
            linker = objects::loadPackage(Name(parsed.map));
        }
        if (!linker) {
            std::fprintf(stderr, "map not found: %s\n", parsed.map.c_str());
            return false;
        }
        int32_t levelRef = linker->findExport(Name("MyLevel"), Name("Level"), "");
        if (levelRef == 0) {
            std::fprintf(stderr, "no level in %s\n", parsed.map.c_str());
            return false;
        }
        level = cast<ULevel>(linker->object(levelRef));
        objects::ensureLoaded(level);
        objects::flushLoads();
        if (replaceTravelInfo) {
            level->travelInfo = arrivalTravelInfo;
        }
        url = mapUrl;
        vm::invalidatePropertyCache();
        actors.clear();
        actorsVersion++;
        moverActorsVersion++;
        actorDestroySeq = 0;
        cycleClassSlots.clear();
        cycleClassVersion = ~uint64_t{0};
        for (UObject* a : level->actors) {
            if (a || actors.size() < 2) {
                actors.push_back(a);
            }
        }
        level->actors = actors;
        collisionHash.clear();
        collisionHash.sync(actors);
        collisionPreSynced = false;
        levelInfo = actors.empty() ? nullptr : actors[0];
        if (!levelInfo) {
            return false;
        }
        timeSeconds = 0;
        frame = 0;
        if (!restored) {
            levelinfo::TimeSeconds(levelInfo) = 0;
        }
        for (UObject* a : actors) {
            if (!a) {
                continue;
            }
            actor::XLevel(a) = level;
            actor::Level(a) = levelInfo;
            if (!levelinfo::bBegunPlay(levelInfo)) {
                for (int i = 0; i < 4; i++) {
                    actor::Touching(a, i) = nullptr;
                }
            }
        }
        deusex::levelLoaded(*this);
        if (restored) {
            savegame::levelRestored(*this);
        }
        for (UObject* obj : objects::all()) {
            if (obj) {
                obj->everReferenced = true;
            }
        }
        for (size_t i = 0; i < actors.size(); ++i) {
            UObject* a = actors[i];
            if (!a) {
                continue;
            }
            a->worldActorSlot = static_cast<int32_t>(i);
            if (a->data) {
                if (UObject* own = actor::Owner(a)) {
                    own->destroyRelationMask |= 1;
                }
                for (int t = 0; t < 4; ++t) {
                    if (UObject* tch = actor::Touching(a, t)) {
                        tch->destroyRelationMask |= 2;
                    }
                }
            }
        }
        levelinfo::TimeSeconds(levelInfo) = timeSeconds;
        char host[256] = {};
#ifdef _WIN32
        if (const char* name = std::getenv("COMPUTERNAME")) {
            std::snprintf(host, sizeof(host), "%s", name);
        }
#else
        gethostname(host, sizeof(host) - 1);
#endif
        std::string computerName(host);
        std::transform(computerName.begin(), computerName.end(), computerName.begin(), [](unsigned char c) {
            return static_cast<char>(std::toupper(c));
        });
        levelinfo::ComputerName(levelInfo) = computerName;
        levelinfo::EngineVersion(levelInfo) = "1100";
        levelinfo::MinNetVersion(levelInfo) = "1100";
        levelinfo::bHighDetailMode(levelInfo) = 1;

        UObject* game = levelinfo::Game(levelInfo);
        if (!game) {
            UClass* gameClass = nullptr;
            std::string gameName = option(parsed, "Game");
            if (!gameName.empty()) {
                gameClass = objects::findClass(gameName);
            }
            if (!gameClass) {
                gameClass = cast<UClass>(levelinfo::DefaultGameType(levelInfo));
            }
            if (!gameClass) {
                auto defaultGame = config::system().get("Engine.Engine", "DefaultGame");
                gameClass = objects::findClass(defaultGame ? *defaultGame : "DeusEx.DeusExGameInfo");
            }
            objects::flushLoads();
            game = spawn(gameClass, nullptr, Name(), {}, {}, nullptr, true);
            levelinfo::Game(levelInfo) = game;
        }
        gameInfo = game;

        if (!levelinfo::bBegunPlay(levelInfo)) {
            levelinfo::bBegunPlay(levelInfo) = 1;
            levelinfo::bStartup(levelInfo) = 1;
            std::string options = optionsString(parsed);
            if (gameInfo) {
                vm::Call(gameInfo, Name("InitGame")).s(options).s("").run();
            }
            auto forEachActor = [this](const std::function<void(UObject*)>& visit) {
                for (size_t i = 0; i < actors.size(); i++) {
                    UObject* a = actors[i];
                    if (a && !a->destroyed) {
                        visit(a);
                    }
                }
            };
            forEachActor([](UObject* a) {
                vm::event(a, Name("PreBeginPlay"));
            });
            forEachActor([](UObject* a) {
                vm::event(a, Name("BeginPlay"));
            });
            forEachActor([this](UObject* a) {
                region(a) = { levelInfo, -1, 0 };
                if (a->hasClassBit(CLS_Pawn)) {
                    *reinterpret_cast<PointRegion*>(pawn::FootRegion(a)) = { levelInfo, -1, 0 };
                    *reinterpret_cast<PointRegion*>(pawn::HeadRegion(a)) = { levelInfo, -1, 0 };
                }
                setLocationZone(a, actor::Location(a), true);
            });
            forEachActor([](UObject* a) {
                actor::LastRenderTime(a) = -10.0f;
            });
            forEachActor([](UObject* a) {
                vm::event(a, Name("PostBeginPlay"));
            });
            forEachActor([](UObject* a) {
                vm::event(a, Name("SetInitialState"));
            });
            forEachActor([this](UObject* a) {
                Name attachTag = actor::AttachTag(a);
                if (!attachTag.none()) {
                    for (UObject* other : actors) {
                        if (other && !other->destroyed && actor::Tag(other) == attachTag) {
                            setBase(a, other, false);
                            break;
                        }
                    }
                    return;
                }
                if (actor::Base(a) || !actor::bCollideWorld(a)) {
                    return;
                }
                bool candidate = a->isA(engineClasses().decoration) || a->isA(engineClasses().inventory) || isPawn(a);
                uint8_t physics = actor::Physics(a);
                if (candidate && (physics == PHYS_None || physics == PHYS_Rotating)) {
                    findBase(a);
                    if (actor::Base(a) == levelInfo) {
                        setBase(a, nullptr, false);
                    }
                }
            });
            levelinfo::bStartup(levelInfo) = 0;
        }
        for (size_t i = 0; i < actors.size(); i++) {
            if (actors[i] && !actors[i]->destroyed) {
                vm::event(actors[i], Name("PostPostBeginPlay"));
            }
        }
        std::vector<UObject*> sorted(actors.begin(), actors.begin() + std::min<ptrdiff_t>(2, static_cast<ptrdiff_t>(actors.size())));
        for (size_t i = 2; i < actors.size(); i++) {
            if (actors[i] && actor::bStatic(actors[i])) {
                sorted.push_back(actors[i]);
            }
        }
        firstDynamicActor = sorted.size();
        for (size_t i = 2; i < actors.size(); i++) {
            if (actors[i] && !actor::bStatic(actors[i])) {
                sorted.push_back(actors[i]);
            }
        }
        actors = sorted;
        actorsVersion++;
        moverActorsVersion++;
        level->actors = actors;
        collisionHash.sync(actors);
        if (gameInfo) {
            vm::event(gameInfo, Name("DetailChange"));
        }
        runtimeStart = objects::all().size();
#ifdef __ANDROID__
        liveRuntimeObjects.clear();
        runtimeScrubEnd = runtimeStart;
#endif

        UClass* playerClass = nullptr;
        std::string className = option(parsed, "Class");
        if (!className.empty()) {
            playerClass = objects::findClass(className);
        }
        if (!playerClass) {
            auto defaultClass = config::user().get("DefaultPlayer", "Class");
            playerClass = objects::findClass(defaultClass ? *defaultClass : "DeusEx.JCDentonMale");
        }
        objects::flushLoads();
        if (gameInfo && playerClass) {
            vm::Call login(gameInfo, Name("Login"));
            login.s(parsed.portal).s(optionsString(parsed)).s("").obj(playerClass).run();
            UObject* pawn = login.returnValue() ? *reinterpret_cast<UObject**>(login.returnValue()) : nullptr;
            if (!pawn) {
                std::string error = login.parameter(2) ? *reinterpret_cast<std::string*>(login.parameter(2)) : std::string();
                std::fprintf(stderr, "login failed: %s\n", error.c_str());
                return false;
            }
            if (!viewport) {
                viewport = objects::newObject(engineClasses().viewport, objects::packageObject(Name("Transient")), Name("Viewport0"), 0);
                UClass* consoleClass = objects::findClass(config::system().get("Engine.Engine", "Console").value_or("Engine.Console"));
                if (consoleClass) {
                    UObject* consoleObject = objects::newObject(consoleClass, objects::packageObject(Name("Transient")), Name(), 0);
                    console::Viewport(consoleObject) = viewport;
                    player::Console(viewport) = consoleObject;
                }
            }
            UObject* oldActor = player::Actor(viewport);
            if (oldActor) {
                playerpawn::Player(oldActor) = nullptr;
            }
            playerpawn::Player(pawn) = viewport;
            player::Actor(viewport) = pawn;
            localPlayer = pawn;
            vm::event(pawn, Name("Possess"));
            vm::event(pawn, Name("TravelPreAccept"));
            std::vector<UObject*> accepted = applyTravel(pawn);
            for (auto it = accepted.rbegin(); it != accepted.rend(); ++it) {
                vm::event(*it, Name("TravelPreAccept"));
            }
            vm::Call(gameInfo, Name("AcceptInventory")).obj(pawn).run();
            for (auto it = accepted.rbegin(); it != accepted.rend(); ++it) {
                vm::event(*it, Name("TravelPostAccept"));
            }
            vm::event(pawn, Name("TravelPostAccept"));
            vm::Call(gameInfo, Name("PostLogin")).obj(pawn).run();
        }
        return true;
    }

    std::string World::travelString(UObject* player) const
    {
        std::string out;
        std::deque<UObject*> queue { player };
        std::unordered_set<UObject*> seen { player };
        while (!queue.empty()) {
            UObject* object = queue.front();
            queue.pop_front();
            char header[512];
            std::snprintf(header, sizeof(header), "Class=%s Name=%s Ptr=%08x\r\n{\r\n", object->cls->pathName().c_str(), object->name.c_str(), object->handle);
            out += header;
            for (UProperty* property : object->cls->properties) {
                if (!(property->propertyFlags & CPF_Travel)) {
                    continue;
                }
                for (int32_t i = 0; i < property->arrayDim; i++) {
                    size_t offset = property->offset + static_cast<size_t>(i) * property->elementSize();
                    if (object->cls->defaultObject && property->equals(object->data + offset, object->cls->defaultObject->data + offset)) {
                        continue;
                    }
                    std::string text;
                    if (property->type == PropType::Object) {
                        UObject* value = *reinterpret_cast<UObject**>(object->data + offset);
                        if (value) {
                            char pointer[16];
                            std::snprintf(pointer, sizeof(pointer), "%08x ", value->handle);
                            text = pointer + value->name.str();
                            if (seen.insert(value).second) {
                                queue.push_back(value);
                            }
                        } else {
                            text = "None";
                        }
                    } else {
                        text = property->toText(object->data + offset);
                        std::replace(text.begin(), text.end(), '\n', '\\');
                    }
                    out += property->name.str();
                    if (property->arrayDim > 1) {
                        out += "[" + std::to_string(i) + "]";
                    }
                    out += "=" + text + "\r\n";
                }
            }
            out += "}\r\n";
        }
        return out;
    }

    std::vector<TravelActor> World::collectTravel()
    {
        std::vector<TravelActor> result;
        UObject* player = localPlayer;
        if (!player || player->destroyed) {
            return result;
        }
        std::vector<UObject*> travellers;
        std::deque<UObject*> queue { player };
        std::unordered_set<UObject*> seen { player };
        while (!queue.empty()) {
            UObject* object = queue.front();
            queue.pop_front();
            bool isActor = object->isA(engineClasses().actor);
            if (isActor && !actor::bTravel(object)) {
                continue;
            }
            if (isActor && !object->destroyed) {
                travellers.push_back(object);
            }
            for (UProperty* property : object->cls->properties) {
                if (!(property->propertyFlags & CPF_Travel) || property->type != PropType::Object) {
                    continue;
                }
                for (int32_t i = 0; i < property->arrayDim; i++) {
                    size_t offset = property->offset + static_cast<size_t>(i) * property->elementSize();
                    if (object->cls->defaultObject && property->equals(object->data + offset, object->cls->defaultObject->data + offset)) {
                        continue;
                    }
                    UObject* value = *reinterpret_cast<UObject**>(object->data + offset);
                    if (value && seen.insert(value).second) {
                        queue.push_back(value);
                    }
                }
            }
        }
        for (UObject* a : travellers) {
            TravelActor entry;
            entry.cls = a->cls;
            entry.original = a;
            entry.isPlayer = a == player;
            for (UProperty* property : a->cls->properties) {
                if (!(property->propertyFlags & CPF_Travel)) {
                    continue;
                }
                for (int32_t i = 0; i < property->arrayDim; i++) {
                    size_t offset = property->offset + static_cast<size_t>(i) * property->elementSize();
                    if (a->cls->defaultObject && property->equals(a->data + offset, a->cls->defaultObject->data + offset)) {
                        continue;
                    }
                    TravelValue value;
                    value.property = property;
                    value.index = i;
                    value.data.resize(property->elementSize() + 16);
                    property->construct(value.data.data());
                    property->copy(value.data.data(), a->data + offset);
                    entry.values.push_back(std::move(value));
                }
            }
            result.push_back(std::move(entry));
        }
        return result;
    }

    void World::releaseTravel(std::vector<TravelActor>& travel)
    {
        for (TravelActor& entry : travel) {
            for (TravelValue& value : entry.values) {
                value.property->destroy(value.data.data());
            }
        }
        travel.clear();
    }

    std::vector<UObject*> World::applyTravel(UObject* player)
    {
        std::vector<UObject*> accepted;
        if (incomingTravel.empty()) {
            return accepted;
        }
        std::unordered_map<UObject*, UObject*> remap;
        std::vector<std::pair<TravelActor*, UObject*>> targets;
        for (TravelActor& entry : incomingTravel) {
            UObject* target = nullptr;
            if (entry.isPlayer) {
                target = player;
            } else {
                target = spawn(entry.cls, player, Name(), actor::Location(player), actor::Rotation(player), nullptr, true);
                if (target) {
                    accepted.push_back(target);
                }
            }
            if (target) {
                remap[entry.original] = target;
                targets.emplace_back(&entry, target);
            }
        }
        for (auto& [entry, target] : targets) {
            for (TravelValue& value : entry->values) {
                UProperty* property = value.property;
                if (!target->cls->isChildOf(cast<UStruct>(property->outer))) {
                    continue;
                }
                uint8_t* destination = target->data + property->offset + static_cast<size_t>(value.index) * property->elementSize();
                if (property->type == PropType::Object) {
                    UObject* reference = *reinterpret_cast<UObject**>(value.data.data());
                    auto mapped = remap.find(reference);
                    if (mapped != remap.end()) {
                        reference = mapped->second;
                    } else if (reference && reference->isA(engineClasses().actor)) {
                        reference = nullptr;
                    }
                    *reinterpret_cast<UObject**>(destination) = reference;
                } else {
                    property->copy(destination, value.data.data());
                }
            }
        }
        releaseTravel(incomingTravel);
        return accepted;
    }

    UObject* World::spawn(UClass* cls, UObject* owner, Name tag, const Vector& location, const Rotator& rotation, UObject* templateActor, bool noCollisionFail, UObject* instigator)
    {
        if (!cls) {
            return nullptr;
        }
        objects::ensureLoaded(cls);
        cls->linkClass();
        if ((cls->classFlags & CLASS_Abstract) || !cls->isChildOf(engineClasses().actor)) {
            std::fprintf(stderr, "spawn failed: class %s is abstract or not an actor\n", cls->name.c_str());
            return nullptr;
        }
        UObject* defaults = cls->defaultObject;
        if (actor::bStatic(defaults) || actor::bNoDelete(defaults)) {
            std::fprintf(stderr, "spawn failed: class %s is static or nodelete\n", cls->name.c_str());
            return nullptr;
        }
        UObject* source = templateActor ? templateActor : defaults;
        Vector spawnLocation = location;
        if ((actor::bCollideWorld(source) || actor::bCollideWhenPlacing(source)) && !noCollisionFail) {
            if (!findSpot(cylinderExtent(source), spawnLocation, false, true)) {
                return nullptr;
            }
        }
        UObject* a = objects::newObject(cls, level && level->outer ? level->outer : objects::packageObject(Name("Transient")), Name(), 0);
        if (templateActor) {
            cls->copyValue(a->data, templateActor->data);
            objects::syncObjectProperties(a);
        }
        if (templateActor && templateActor->data && a->data) {
            for (size_t offset : objectReferences(cls)) {
                UObject* ref = *reinterpret_cast<UObject**>(a->data + offset);
                if (ref) {
                    ref->everReferenced = true;
                }
            }
            if (UObject* own = actor::Owner(a)) {
                own->destroyRelationMask |= 1;
            }
            for (int t = 0; t < 4; ++t) {
                if (UObject* tch = actor::Touching(a, t)) {
                    tch->destroyRelationMask |= 2;
                }
            }
        }
        a->worldActorSlot = static_cast<int32_t>(actors.size());
        actors.push_back(a);
        actorsVersion++;
        if (a->hasClassBit(CLS_Mover)) {
            moverActorsVersion++;
        }
        if (level) {
            level->actors = actors;
        }
        actor::Tag(a) = tag.none() ? cls->name : tag;
        actor::Level(a) = levelInfo;
        actor::XLevel(a) = level;
        actor::bTicked(a) = tickParity ? 0 : 1;
        actor::Brush(a) = nullptr;
        actor::Location(a) = spawnLocation;
        actor::OldLocation(a) = spawnLocation;
        actor::Rotation(a) = rotation;
        collisionHash.update(a);
        collisionPreSynced = false;
        region(a) = { levelInfo, -1, 0 };
        if (a->hasClassBit(CLS_Pawn)) {
            *reinterpret_cast<PointRegion*>(pawn::FootRegion(a)) = { levelInfo, -1, 0 };
            *reinterpret_cast<PointRegion*>(pawn::HeadRegion(a)) = { levelInfo, -1, 0 };
        }
        if (engineClasses().playerPawnExt && a->isA(engineClasses().playerPawnExt)) {
            uint8_t* flagBase = a->propertyAddress(Name("flagBase"));
            UClass* flagClass = objects::findClass("Extension.FlagBase");
            if (flagBase && flagClass && !*reinterpret_cast<UObject**>(flagBase)) {
                *reinterpret_cast<UObject**>(flagBase) = objects::newObject(flagClass, objects::packageObject(Name("Transient")), Name(), 0);
            }
        }
        if (owner) {
            setOwner(a, owner);
        }
        actor::Instigator(a) = instigator;
        if (instigator) {
            instigator->everReferenced = true;
        }
        vm::event(a, Name("Spawned"));
        vm::event(a, Name("PreBeginPlay"));
        vm::event(a, Name("BeginPlay"));
        if (a->destroyed || actor::bDeleteMe(a)) {
            return nullptr;
        }
        setLocationZone(a, actor::Location(a));
        actor::LastRenderTime(a) = -10.0f;
        vm::event(a, Name("PostBeginPlay"));
        if (a->destroyed) {
            return nullptr;
        }
        if (!noCollisionFail && encroaches(a, actor::Location(a))) {
            destroy(a);
            return nullptr;
        }
        vm::event(a, Name("SetInitialState"));
        if (a->destroyed) {
            return nullptr;
        }
        if (!actor::Base(a) && actor::bCollideWorld(a) && (a->isA(engineClasses().decoration) || a->isA(engineClasses().inventory) || isPawn(a))) {
            uint8_t physics = actor::Physics(a);
            if (physics == PHYS_None || physics == PHYS_Rotating) {
                findBase(a);
            }
        }
        vm::event(a, Name("PostPostBeginPlay"));
        if (a->destroyed) {
            return nullptr;
        }
        if (inTick) {
            newlySpawned.push_back(a);
        }
        return a;
    }

#ifdef __ANDROID__
    // Read the authoritative fields after Destroyed returns. Actor property
    // addresses can be written directly by scripts and native callbacks.
    template<bool checkWholeBlock>
    static size_t firstDestroyRelation(const std::vector<UObject*>& actors, UObject* victim, size_t& victimSlot)
    {
        constexpr size_t blockSize = 8;
        for (size_t start = 0; start < actors.size(); start += blockSize) {
            const size_t count = std::min(blockSize, actors.size() - start);
            const uint8_t* properties[blockSize];
            for (size_t j = 0; j < count; ++j) {
                UObject* holder = actors[start + j];
                if (holder == victim && victimSlot == actors.size()) {
                    victimSlot = start + j;
                }
                properties[j] = nullptr;
                if (holder && holder != victim && !holder->destroyed) {
                    if (!holder->data) {
                        return start; // Leave this entire unverified block to the normal loop.
                    }
                    properties[j] = holder->data;
                }
            }
            unsigned hasRelation = 0;
            for (size_t j = 0; j < count; ++j) {
                const uint8_t* data = properties[j];
                if (data) {
                    UObject* owner;
                    UObject* touching[4];
                    std::memcpy(&owner, data + offsets_actor.Owner, sizeof(owner));
                    std::memcpy(touching, data + offsets_actor.Touching, sizeof(touching));
                    if constexpr (checkWholeBlock) {
                        hasRelation |= owner == victim;
                        for (UObject* contact : touching) {
                            hasRelation |= contact == victim;
                        }
                    } else if (owner == victim || std::find(touching, touching + 4, victim) != touching + 4) {
                        return start + j;
                    }
                }
            }
            if (hasRelation) {
                // Re-read this block in slot order before dispatching callbacks.
                return start;
            }
        }
        return actors.size();
    }
#endif

    bool World::destroy(UObject* a)
    {
        if (!a) {
            return false;
        }
        if (actor::bStatic(a) || actor::bNoDelete(a)) {
            return false;
        }
        if (actor::bDeleteMe(a) || a->destroyed) {
            return true;
        }
        if (a->stateFrame && a->stateFrame->state) {
            vm::event(a, Name("EndState"));
            if (a->destroyed) {
                return true;
            }
        }
        if (actor::Base(a)) {
            setBase(a, nullptr, true);
        }
        if (actor::StandingCount(a) > 0) {
            for (UObject* other : actors) {
                if (other && actor::Base(other) == a) {
                    setBase(other, nullptr, true);
                }
            }
        }
        collisionHash.remove(a);
        collisionPreSynced = false;
        vm::event(a, Name("Destroyed"));
        if (a->destroyed) {
            return true;
        }
        // Callbacks may spawn actors and reallocate the vector. Keep the original
        // scan limit, but resolve the next slot only after the callback returns.
        const size_t limit = actors.size();
        size_t first = 0;
#ifdef __ANDROID__
        size_t victimSlot = limit;
        bool slotKnown = false;
        if (trackDestroyRelations && a->destroyRelationMask == 0) {
            first = limit;
            if (a->worldActorSlot >= 0 && static_cast<size_t>(a->worldActorSlot) < actors.size()
                && actors[static_cast<size_t>(a->worldActorSlot)] == a) {
                victimSlot = static_cast<size_t>(a->worldActorSlot);
                slotKnown = true;
            }
        } else if (proveDestroyRelations) {
            first = blockDestroyRelations ? firstDestroyRelation<true>(actors, a, victimSlot)
                                          : firstDestroyRelation<false>(actors, a, victimSlot);
            slotKnown = first == limit;
        } else
#endif
        if (parallelDestroy && inTick && runScrubPair && limit >= 512) {
            // Only the prefix before the first callback is safe to skip. A
            // LostChild or UnTouch handler can change any subsequent slot.
            auto firstRelated = [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i) {
                    UObject* other = actors[i];
                    if (other && other != a && !other->destroyed) {
                        UObject* const* touching = &actor::Touching(other, 0);
                        if (actor::Owner(other) == a || std::find(touching, touching + 4, a) != touching + 4) {
                            return i;
                        }
                    }
                }
                return limit;
            };
            const size_t middle = limit / 2;
            size_t tail = limit;
            runScrubPair([&] { tail = firstRelated(middle, limit); },
                         [&] { first = firstRelated(0, middle); });
            first = std::min(first, tail);
        }
        for (size_t index = first; index < limit && index < actors.size(); ++index) {
            UObject* other = actors[index];
            if (!other || other == a || other->destroyed) {
                continue;
            }
            if (actor::Owner(other) == a) {
                setOwner(other, nullptr);
            } else {
                for (int i = 0; i < 4; i++) {
                    if (actor::Touching(other, i) == a) {
                        endTouch(a, other, true);
                    }
                }
            }
        }
        if (actor::Owner(a)) {
            vm::Call(actor::Owner(a), Name("LostChild")).obj(a).run();
#ifdef __ANDROID__
            // Even on the no-relation path the final callback can move slots.
            slotKnown = false;
#endif
        }
#ifdef __ANDROID__
        if (!slotKnown && trackDestroyRelations && a->worldActorSlot >= 0
            && static_cast<size_t>(a->worldActorSlot) < actors.size()
            && actors[static_cast<size_t>(a->worldActorSlot)] == a) {
            victimSlot = static_cast<size_t>(a->worldActorSlot);
            slotKnown = true;
        }
#endif
        auto it =
#ifdef __ANDROID__
            slotKnown ? actors.begin() + static_cast<ptrdiff_t>(victimSlot) :
#endif
            std::find(actors.begin(), actors.end(), a);
        if (it != actors.end()) {
            *it = nullptr;
        }
        a->worldActorSlot = -1;
        actorsVersion++;
        if (a->hasClassBit(CLS_Mover)) {
            moverActorsVersion++;
        }
        actor::bDeleteMe(a) = 1;
        if (UObject* iterator = actor::RenderInterface(a)) {
            actor::RenderInterface(a) = nullptr;
            if (!iterator->destroyed) {
                objects::destroyObject(iterator);
            }
        }
        a->destroyed = true;
        actorDestroySeq++;
        collisionHash.remove(a);
        collisionPreSynced = false;
        audio::actorDestroyed(a);
        if (localPlayer == a) {
            localPlayer = nullptr;
        }
        destroyedActors.push_back(a);
        pendingCleanup = true;
        return true;
    }

    std::shared_ptr<const std::vector<UObject*>> World::liveActors()
    {
        if (!liveActorsCache || liveActorsVersion != actorsVersion || liveActorsDestroys != actorDestroySeq) {
            auto list = std::make_shared<std::vector<UObject*>>();
            list->reserve(actors.size());
            for (UObject* a : actors) {
                if (a && !a->destroyed) {
                    list->push_back(a);
                }
            }
            liveActorsCache = list;
            liveActorsVersion = actorsVersion;
            liveActorsDestroys = actorDestroySeq;
        }
        return liveActorsCache;
    }

    UObject* World::nextCycledPawn(size_t& slot, size_t& limit, size_t& scanned)
    {
        return nextCycledActor(engineClasses().pawn, slot, limit, scanned);
    }

    UObject* World::nextCycledActor(const UClass* cls, size_t& slot, size_t& limit, size_t& scanned)
    {
        const size_t count = actors.size();
        limit = std::min(limit, count);
        if (scanned >= limit) {
            return nullptr;
        }
        if (cycleClassVersion != actorsVersion) {
            cycleClassSlots.clear();
            cycleClassVersion = actorsVersion;
        }
        auto [it, inserted] = cycleClassSlots.try_emplace(cls);
        std::vector<size_t>& slots = it->second;
        if (inserted) {
            for (size_t i = 0; i < count; i++) {
                UObject* actor = actors[i];
                if (actor && (!cls || actor->isA(cls))) {
                    slots.push_back(i);
                }
            }
        }
        // Keep the original budget in actor slots, including skipped slots.
        // The script body may have changed the list since the previous call.
        while (scanned < limit) {
            if (slot >= count) {
                slot = 0;
            }
            const size_t end = slot + std::min(limit - scanned, count - slot);
            auto next = std::lower_bound(slots.begin(), slots.end(), slot);
            for (; next != slots.end() && *next < end; ++next) {
                UObject* actor = actors[*next];
                if (actor && !actor->destroyed) {
                    scanned += *next - slot + 1;
                    slot = *next + 1;
                    return actor;
                }
            }
            scanned += end - slot;
            slot = end;
        }
        return nullptr;
    }

    void World::cleanupDestroyed()
    {
        if (!pendingCleanup) {
            return;
        }
        pendingCleanup = false;
        UEventManager* manager = levelInfo ? cast<UEventManager>(levelinfo::EventManager(levelInfo)) : nullptr;
        bool needsScrub = !skipUnreferencedScrub;
        for (UObject* a : destroyedActors) {
            if (a && (a->everReferenced || (!fastDecalAndClean && a->destroyRelationMask != 0))) {
                needsScrub = true;
            }
            if (manager) {
                manager->destroyActor(a);
            }
        }
        destroyedActors.clear();
        if (needsScrub) {
            struct ScrubJob {
                uint8_t* data;
                const ScrubLayout* layout;
            };
            static std::vector<ScrubJob> jobs[2];
            jobs[0].clear();
            jobs[1].clear();
            const bool shortRuns = shortScrub;
            const bool filterImmortal = filterImmortalRefs;
            const bool parallel = parallelScrub && quadScrub && runScrubPair && actors.size() >= 256;
            if (parallel) {
                for (auto& batch : jobs) {
                    if (batch.capacity() < actors.size() / 2) {
                        batch.reserve(actors.size() / 2);
                    }
                }
            }
            // Return liveness, even for a registered object whose properties have
            // not yet been loaded: a later cleanup may need to scrub its data.
            auto scrub = [&](UObject* object) {
                if (!object || object->destroyed) {
                    return false;
                }
                if (!object->data || !object->cls) {
                    return true;
                }
                if (quadScrub) {
                    const auto& layout = scrubLayout(object->cls, shortRuns, filterImmortal);
                    if (layout.quads.empty() && layout.singles.empty() && (!shortRuns || (layout.pairs.empty() && layout.triples.empty()))) {
                        return true;
                    }
                    if (parallel) {
                        // Duplicate visits to the same object always go to the same thread.
                        // Resolve the lazy class layouts here, before launching either scan.
                        jobs[(object->handle >> 5) & 1].push_back({object->data, &layout});
                    } else {
                        scrubPackedReferences(object->data, layout, shortRuns);
                    }
                    return true;
                }
                for (size_t offset : objectReferences(object->cls, filterImmortal)) {
                    UObject*& reference = *reinterpret_cast<UObject**>(object->data + offset);
                    if (reference && reference->destroyed) {
                        reference = nullptr;
                    }
                }
                return true;
            };
            const std::vector<UObject*>& all = objects::all();
            for (UObject* a : actors) {
                // Registered runtime actors are also visited by the pass below. Handles
                // are table indices; preserve coverage for actors outside that table.
                if (singleScrub && a && a->handle >= runtimeStart && a->handle < all.size() && all[a->handle] == a) {
                    continue;
                }
                scrub(a);
            }
#ifdef __ANDROID__
            if (liveRuntimeScrub && !objects::editorMode()) {
                // Gameplay destruction is final. Retire newly dead entries, then
                // visit the append-only registry tail in the same order as a full scan.
                std::erase_if(liveRuntimeObjects, [&](UObject* object) { return !scrub(object); });
                for (size_t i = runtimeScrubEnd; i < all.size(); ++i) {
                    if (scrub(all[i])) {
                        liveRuntimeObjects.push_back(all[i]);
                    }
                }
                runtimeScrubEnd = all.size();
            } else
#endif
            {
#ifdef __ANDROID__
                liveRuntimeObjects.clear();
                runtimeScrubEnd = runtimeStart;
#endif
                for (size_t i = runtimeStart; i < all.size(); i++) {
                    scrub(all[i]);
                }
            }
            if (parallel) {
                auto scan = [&](int batch) {
                    for (const ScrubJob& job : jobs[batch]) {
                        scrubPackedReferences(job.data, *job.layout, shortRuns);
                    }
                };
                runScrubPair([&] { scan(0); }, [&] { scan(1); });
            }
        }
        actors.erase(std::remove(actors.begin() + std::min<ptrdiff_t>(2, static_cast<ptrdiff_t>(actors.size())), actors.end(), nullptr), actors.end());
        for (size_t i = 0; i < actors.size(); ++i) {
            if (actors[i]) {
                actors[i]->worldActorSlot = static_cast<int32_t>(i);
            }
        }
        actorsVersion++;
        if (level) {
            level->actors = actors;
        }
    }

    bool World::inStasis(UObject* a)
    {
        if (timeSeconds - actor::LastRenderTime(a) <= 5.0f || !actor::bStasis(a)) {
            return false;
        }
        uint8_t physics = actor::Physics(a);
        if (!actor::bForceStasis(a) && physics != PHYS_None && physics != PHYS_Rotating) {
            return false;
        }
        uint8_t zone = region(a).zoneNumber;
        float zoneRenderTime = level && level->model && zone < level->model->zones.size() ? level->model->zones[zone].lastRenderTime : 0.0f;
        return timeSeconds - zoneRenderTime > 5.0f || actor::DistanceFromPlayer(a) > 1200.0f;
    }

    static inline float tickNowMs()
    {
        return profNowMs();
    }

    bool World::tickActor(UObject* a, float deltaSeconds)
    {
        if (!a || a->destroyed) {
            return true;
        }
        UObject* owner = actor::Owner(a);
        if (owner && !owner->destroyed && actor::bTicked(owner) != tickParity) {
            newlySpawned.push_back(a);
            return false;
        }
        actor::bTicked(a) = tickParity;
        const float lastRenderTime = actor::LastRenderTime(a);
        const float unseenTime = timeSeconds - lastRenderTime;
        const bool isScriptedPawn = a->hasClassBit(CLS_ScriptedPawn);
#ifdef __ANDROID__
        bool distSqComputed = false;
        float cachedDistSq = 0.0f;
        auto playerDistSq = [&]() -> float {
            if (!distSqComputed) {
                distSqComputed = true;
                cachedDistSq = (actor::Location(a) - cachedPlayerLoc).sizeSquared();
            }
            return cachedDistSq;
        };
#endif
        if (isScriptedPawn && scriptedpawn::bDisappear(a) && unseenTime > 5.0f) {
            destroy(a);
            return true;
        }
        const uint8_t phys = actor::Physics(a);
        if (unseenTime > 5.0f && actor::bStasis(a)
            && (actor::bForceStasis(a) || phys == PHYS_None || phys == PHYS_Rotating)) {
            const uint8_t zone = region(a).zoneNumber;
            const float zoneRenderTime = level && level->model && zone < level->model->zones.size() ? level->model->zones[zone].lastRenderTime : 0.0f;
#ifdef __ANDROID__
            const bool farForStasis = hasCachedPlayerLoc ? (playerDistSq() > 1440000.0f) : (actor::DistanceFromPlayer(a) > 1200.0f);
#else
            const bool farForStasis = actor::DistanceFromPlayer(a) > 1200.0f;
#endif
            if (timeSeconds - zoneRenderTime > 5.0f || farForStasis) {
                if (actor::bTransient(a) && actor::Role(a) >= 2) {
                    destroy(a);
                }
                return true;
            }
        }
#ifdef __ANDROID__
        if (a != localPlayer && !actor::bAlwaysTick(a)) {
            if (a->hasClassBit(CLS_Animal) || a->hasClassBit(CLS_FlockPawn)) {
                if (unseenTime > 1.5f
                    && (hasCachedPlayerLoc ? (playerDistSq() > 490000.0f) : (actor::DistanceFromPlayer(a) > 700.0f))
                    && pawn::Enemy(a) == nullptr) {
                    if (((frame + a->handle) & 3u) != 0) {
                        return true;
                    }
                    deltaSeconds = std::min(deltaSeconds * 4.0f, 0.16f);
                }
            } else if (owner && !owner->destroyed && owner != localPlayer) {
                bool playerOwned = false;
                UObject* ancestor = owner;
                for (int depth = 0; depth < 4 && ancestor && !ancestor->destroyed; depth++) {
                    if (ancestor == localPlayer) {
                        playerOwned = true;
                        break;
                    }
                    ancestor = actor::Owner(ancestor);
                }
                if (!playerOwned) {
                    const float ownerUnseen = timeSeconds - actor::LastRenderTime(owner);
                    const float ownerDistSq = hasCachedPlayerLoc
                        ? (actor::Location(owner) - cachedPlayerLoc).sizeSquared()
                        : (actor::DistanceFromPlayer(owner) * actor::DistanceFromPlayer(owner));
                    if (a->hasClassBit(CLS_Decal)) {
                        if (ownerUnseen > 0.5f && ownerDistSq > 250000.0f) {
                            return true;
                        }
                        if (owner->hasClassBit(CLS_Pawn) && actor::Velocity(owner).sizeSquared() < 1.0f && ((frame + a->handle) & 3u) != 0) {
                            return true;
                        }
                    }
                    if (phys == PHYS_None && a->hasClassBit(CLS_Inventory)
                        && ownerUnseen > 1.0f && ownerDistSq > 360000.0f
                        && (!owner->hasClassBit(CLS_Pawn) || pawn::Enemy(owner) == nullptr)
                        && (!a->stateFrame || a->stateFrame->latentAction == 0)) {
                        const float tr = actor::TimerRate(a);
                        if (tr <= 0.0f) {
                            return true;
                        }
                        float& tc = actor::TimerCounter(a);
                        if (tc + deltaSeconds < tr) {
                            tc += deltaSeconds;
                            return true;
                        }
                    }
                    if (phys == PHYS_None && actor::bHidden(a) && actor::TimerRate(a) <= 0.0f
                        && actor::LightType(a) == 0
                        && (!a->stateFrame || a->stateFrame->latentAction == 0)
                        && ownerUnseen > 1.5f && ownerDistSq > 810000.0f) {
                        return true;
                    }
                }
            } else if (!owner && phys == PHYS_None && a->hasClassBit(CLS_Inventory)
                && (!a->stateFrame || a->stateFrame->latentAction == 0)
                && unseenTime > 3.0f
                && (hasCachedPlayerLoc ? (playerDistSq() > 1000000.0f) : (actor::DistanceFromPlayer(a) > 1000.0f))) {
                const float tr = actor::TimerRate(a);
                if (tr <= 0.0f) {
                    return true;
                }
                float& tc = actor::TimerCounter(a);
                if (tc + deltaSeconds < tr) {
                    tc += deltaSeconds;
                    return true;
                }
            } else if (isScriptedPawn
                && (phys == PHYS_Walking || phys == PHYS_None)
                && unseenTime > 2.0f
                && pawn::Enemy(a) == nullptr
                && !pawn::bOnFire(a)
                && scriptedpawn::BleedRate(a) <= 0.0f) {
                const float distSq = hasCachedPlayerLoc ? playerDistSq() : (actor::DistanceFromPlayer(a) * actor::DistanceFromPlayer(a));
                if (distSq > 2560000.0f) {
                    if (((frame + a->handle) & 3u) != 0) {
                        return true;
                    }
                    deltaSeconds = std::min(deltaSeconds * 4.0f, 0.16f);
                } else if (distSq > 810000.0f) {
                    if (((frame + a->handle) & 1u) != 0) {
                        return true;
                    }
                    deltaSeconds = std::min(deltaSeconds * 2.0f, 0.12f);
                }
            } else if (phys == PHYS_None && a->cls) {
                static const Name nameSeagullGen("SeagullGenerator");
                static const Name nameSecCam("SecurityCamera");
                if (a->cls->name == nameSeagullGen) {
                    if (((frame + a->handle) & 3u) != 0) {
                        return true;
                    }
                    deltaSeconds = std::min(deltaSeconds * 4.0f, 0.16f);
                } else if (a->cls->name == nameSecCam && unseenTime > 2.0f
                    && (hasCachedPlayerLoc ? (playerDistSq() > 1000000.0f) : (actor::DistanceFromPlayer(a) > 1000.0f))) {
                    if (((frame + a->handle) & 3u) != 0) {
                        return true;
                    }
                    deltaSeconds = std::min(deltaSeconds * 4.0f, 0.16f);
                }
            }
        }
        if (hasCachedPlayerLoc && !actor::bStatic(a)
            && (isScriptedPawn || a->hasClassBit(CLS_Pawn)
                || (a->cls && a->cls->classTickFunc && (!vm::skipNoopCalls || !a->cls->classTickFunc->isNoop || a->cls->classTickFunc->scriptOverride))
                || (a->stateFrame && (a->stateFrame->code || (a->stateFrame->state && a->stateFrame->state->tickFunc))))) {
            actor::DistanceFromPlayer(a) = std::sqrt(playerDistSq());
        }
#endif
        if (isScriptedPawn && !deusex::scriptedPawnTick(*this, a, deltaSeconds)) {
            return true;
        }

        if (actor::Mesh(a)) {
            updateAnimation(a, deltaSeconds);
            if (a->destroyed) {
                return true;
            }
        }

        const bool detail = profDetail;
        float t2 = detail ? tickNowMs() : 0.0f;
        bool isPlayer = (a == localPlayer) || (a->hasClassBit(CLS_PlayerPawn) && playerPawnOf(a) != nullptr);
        if (!isPlayer) {
            if (levelinfo::bPlayersOnly(levelInfo)) {
                return true;
            }
            static const int32_t tickProbe = vm::probeIndex(Name("Tick"));
            UFunction* tickFn = nullptr;
            if (a->cls) {
                bool probing = true;
                if (a->stateFrame) {
                    const StateFrame& sf = *a->stateFrame;
                    if (tickProbe >= 0 && ((sf.disabledProbes & (1ull << tickProbe)) || (sf.state && !(sf.state->ignoreMask & (1ull << tickProbe))))) {
                        probing = false;
                    } else if (sf.state && sf.state->tickFunc) {
                        tickFn = sf.state->tickFunc;
                    }
                }
                if (probing && !tickFn) {
                    tickFn = a->cls->classTickFunc;
                }
            }
            bool ranTick = false;
            if (tickFn && (!vm::skipNoopCalls || !tickFn->isNoop || tickFn->scriptOverride)) {
                vm::Call tick(a, tickFn);
                if (tick.valid()) {
                    ranTick = true;
                    profTickVmCount++;
                    tick.f(deltaSeconds).run();
                }
            }
            if (detail) {
                float dt = tickNowMs() - t2;
                profTickActorVmMs += dt;
                if (dt > profTickTopMs && a->cls) {
                    profTickTopMs = dt;
                    profTickTopClass = a->cls->name.c_str();
                }
                if (ranTick && a->cls) {
                    auto& stat = profClassStats[a->cls];
                    stat.first += dt;
                    stat.second += 1;
                }
            }
        } else {
            if (inputHook) {
                inputHook(a, deltaSeconds);
            }
            static const Name namePlayerInput("PlayerInput");
            vm::Call playerInput(a, namePlayerInput);
            if (playerInput.valid()) {
                playerInput.f(deltaSeconds).run();
            }
            static const Name namePlayerTick("PlayerTick");
            vm::Call playerTick(a, namePlayerTick);
            if (playerTick.valid()) {
                playerTick.f(deltaSeconds).run();
            }
            if (inputHook) {
                inputHook(a, -1.0f);
            }
            if (detail) {
                profTickPlayerVmMs += tickNowMs() - t2;
            }
        }
        if (a->destroyed) {
            return true;
        }

        if (a->stateFrame) {
            if (a->stateFrame->latentAction != 0) {
                latent::poll(a, deltaSeconds);
            }
            if (a->stateFrame && a->stateFrame->code && a->stateFrame->latentAction == 0) {
                vm::runStateCode(a);
            }
        }
        if (a->destroyed) {
            return true;
        }

        float timerRate = actor::TimerRate(a);
        if (timerRate > 0) {
            float& counter = actor::TimerCounter(a);
            counter += deltaSeconds;
            if (counter >= timerRate) {
                int passed = static_cast<int>(counter / timerRate);
                counter -= timerRate * static_cast<float>(passed);
                if (!actor::bTimerLoop(a)) {
                    actor::TimerRate(a) = 0;
                }
                static const Name nameTimer("Timer");
                vm::event(a, nameTimer);
                if (a->destroyed) {
                    return true;
                }
            }
        }

        float& lifeSpan = actor::LifeSpan(a);
        if (lifeSpan != 0) {
            lifeSpan -= deltaSeconds;
            if (lifeSpan <= 0.0001f) {
                static const Name nameExpired("Expired");
                vm::event(a, nameExpired);
                destroy(a);
                return true;
            }
        }

        if (actor::Physics(a) != PHYS_None) {
            if (detail) {
                float t4 = tickNowMs();
                performPhysics(a, deltaSeconds);
                profTickPhysMs += tickNowMs() - t4;
            } else {
                performPhysics(a, deltaSeconds);
            }
        }
        if (a->destroyed) {
            return true;
        }

        if (a->hasClassBit(CLS_Pawn)) {
            if (pawn::bIsPlayer(a)) {
                static const Name nameUpdateEyeHeight("UpdateEyeHeight");
                vm::Call eyeHeight(a, nameUpdateEyeHeight);
                if (eyeHeight.valid()) {
                    eyeHeight.f(deltaSeconds).run();
                }
            }
            tickPawnSenses(a, deltaSeconds);
            float& painTime = pawn::PainTime(a);
            if (painTime > 0) {
                painTime -= deltaSeconds;
                if (painTime < 0.001f) {
                    painTime = 0;
                    static const Name namePainTimer("PainTimer");
                    vm::event(a, namePainTimer);
                }
            }
            float& speechTime = pawn::SpeechTime(a);
            if (speechTime > 0) {
                speechTime -= deltaSeconds;
                if (speechTime < 0.001f) {
                    speechTime = 0;
                    static const Name nameSpeechTimer("SpeechTimer");
                    vm::event(a, nameSpeechTimer);
                }
            }
        }
        return true;
    }

    void World::tick(float deltaSeconds)
    {
        if (!levelInfo) {
            return;
        }
        vm::resetRunaway();
        float dilation = levelinfo::TimeDilation(levelInfo);
        if (dilation <= 0) {
            dilation = 1;
        }
        float delta = deltaSeconds * dilation + pendingSeconds;
        if (delta < 0.005f) {
            pendingSeconds = delta;
            return;
        }
        pendingSeconds = 0;
        timeSeconds += delta;
        levelinfo::TimeSeconds(levelInfo) = timeSeconds;
        std::time_t now = std::time(nullptr);
        static std::time_t lastCalendarSec = 0;
        if (now != lastCalendarSec) {
            lastCalendarSec = now;
            std::tm local = *std::localtime(&now);
            levelinfo::Year(levelInfo) = local.tm_year + 1900;
            levelinfo::Month(levelInfo) = local.tm_mon + 1;
            levelinfo::DayOfWeek(levelInfo) = local.tm_wday;
            levelinfo::Day(levelInfo) = local.tm_mday;
            levelinfo::Hour(levelInfo) = local.tm_hour;
            levelinfo::Minute(levelInfo) = local.tm_min;
            levelinfo::Second(levelInfo) = local.tm_sec;
        }
        delta = std::clamp(delta, 0.005f, 0.4f);
        frame++;

        auto nowMs = []() {
            return profNowMs();
        };
        float tw0 = nowMs();
        paused = !levelinfo::Pauser(levelInfo).empty();
        if (!collisionPreSynced) {
            collisionHash.sync(actors, firstDynamicActor);
        }
        collisionPreSynced = false;
        hasCachedPlayerLoc = (localPlayer && !localPlayer->destroyed);
        if (hasCachedPlayerLoc) {
            cachedPlayerLoc = actor::Location(localPlayer);
#ifdef __ANDROID__
            if (frame <= 1) {
                for (size_t i = firstDynamicActor; i < actors.size(); i++) {
                    UObject* a = actors[i];
                    if (a && !a->destroyed && !actor::bStatic(a)) {
                        actor::DistanceFromPlayer(a) = (actor::Location(a) - cachedPlayerLoc).size();
                    }
                }
            }
#else
            for (size_t i = firstDynamicActor; i < actors.size(); i++) {
                if (i + 2 < actors.size() && actors[i + 2]) {
                    __builtin_prefetch(actors[i + 2], 0, 1);
                }
                if (i + 1 < actors.size() && actors[i + 1] && actors[i + 1]->data) {
                    __builtin_prefetch(actors[i + 1]->data, 0, 1);
                }
                UObject* a = actors[i];
                if (a && !a->destroyed && !actor::bStatic(a)) {
                    actor::DistanceFromPlayer(a) = (actor::Location(a) - cachedPlayerLoc).size();
                }
            }
#endif
        }
        float tw1 = nowMs();
        profSyncMs = tw1 - tw0;
        profTickPlayerVmMs = 0;
        profTickActorVmMs = 0;
        profTickVmCount = 0;
        profBasedIndexBuilds = 0;
        profBasedIndexReuses = 0;
        profTickTopMs = 0;
        profTickTopClass = "";
        profTickPhysMs = 0;
        if (profDetail) {
            profClassStats.clear();
        }
        int tickedActors = 0;
        if (!paused) {
            inTick = true;
            newlySpawned.clear();
            int updated = 0;
            for (size_t i = firstDynamicActor; i < actors.size(); i++) {
                if (i + 4 < actors.size() && actors[i + 4]) {
                    __builtin_prefetch(actors[i + 4], 0, 1);
                }
                if (i + 3 < actors.size() && actors[i + 3]) {
                    UObject* pa = actors[i + 3];
                    if (pa->data) {
                        __builtin_prefetch(pa->data, 0, 1);
                        __builtin_prefetch(pa->data + offsets_actor.Physics, 0, 1);
                        __builtin_prefetch(pa->data + offsets_actor.Mesh, 0, 1);
                    }
                    if (pa->stateFrame) {
                        __builtin_prefetch(pa->stateFrame.get(), 0, 1);
                    }
                }
                UObject* a = actors[i];
                if (!a || a->destroyed) {
                    continue;
                }
#ifdef __ANDROID__
                const auto& sf = a->stateFrame;
                if ((!sf || (sf->latentAction == 0 && !sf->code && (!sf->state || !sf->state->tickFunc || (vm::skipNoopCalls && sf->state->tickFunc->isNoop && !sf->state->tickFunc->scriptOverride))))
                    && !a->hasClassBit(CLS_Pawn)
                    && !a->hasClassBit(CLS_Mover)
                    && !actor::bTransient(a)
                    && actor::Physics(a) == PHYS_None
                    && actor::TimerRate(a) <= 0.0f
                    && actor::LifeSpan(a) == 0.0f
                    && (!a->cls || !a->cls->classTickFunc || (vm::skipNoopCalls && a->cls->classTickFunc->isNoop && !a->cls->classTickFunc->scriptOverride))
                    && (!actor::Mesh(a) || actor::AnimSequence(a).none() || (actor::AnimRate(a) == 0.0f && actor::TweenRate(a) == 0.0f))) {
                    actor::bTicked(a) = tickParity;
                    continue;
                }
#endif
                tickedActors++;
                updated += tickActor(a, delta) ? 1 : 0;
            }
            while (!newlySpawned.empty() && updated) {
                std::vector<UObject*> pending;
                pending.swap(newlySpawned);
                updated = 0;
                for (auto it = pending.rbegin(); it != pending.rend(); ++it) {
                    UObject* a = *it;
                    if (!a->destroyed && actor::bTicked(a) != tickParity) {
                        tickedActors++;
                        updated += tickActor(a, delta) ? 1 : 0;
                    }
                }
            }
            inTick = false;
            float tw2 = nowMs();
            profActorMs = tw2 - tw1;
            if (!levelinfo::bPlayersOnly(levelInfo)) {
                aiEvents();
            }
            profAiMs = nowMs() - tw2;
            profTickedCount = tickedActors;
        } else {
            for (size_t i = firstDynamicActor; i < actors.size(); i++) {
                if (i + 2 < actors.size() && actors[i + 2]) {
                    __builtin_prefetch(actors[i + 2], 0, 1);
                }
                if (i + 1 < actors.size() && actors[i + 1] && actors[i + 1]->data) {
                    __builtin_prefetch(actors[i + 1]->data, 0, 1);
                }
                UObject* a = actors[i];
                if (!a || a->destroyed) {
                    continue;
                }
                if (playerPawnOf(a)) {
                    if (inputHook) {
                        inputHook(a, delta);
                    }
                    static const Name namePlayerInput("PlayerInput");
                    vm::Call playerInput(a, namePlayerInput);
                    if (playerInput.valid()) {
                        playerInput.f(delta).run();
                    }
                    for (UProperty* property : a->cls->properties) {
                        if ((property->propertyFlags & CPF_Input) && property->type == PropType::Float) {
                            *reinterpret_cast<float*>(a->data + property->offset) = 0;
                        }
                    }
                } else if (actor::bAlwaysTick(a)) {
                    tickActor(a, delta);
                }
            }
        }
        tickParity = tickParity ? 0 : 1;
        float twc = nowMs();
        cleanupDestroyed();
        profCleanupMs = nowMs() - twc;
    }

    bool World::calcView(Vector& location, Rotator& rotation, float& fov)
    {
        UObject* viewer = localPlayer;
        if (!viewer || viewer->destroyed) {
            return false;
        }
        location = actor::Location(viewer);
        rotation = actor::Rotation(viewer);
        fov = pawn::FovAngle(viewer);
        static const Name namePlayerCalcView("PlayerCalcView");
        vm::Call call(viewer, namePlayerCalcView);
        if (call.valid()) {
            call.obj(viewer).v(location).r(rotation).run();
            location = *reinterpret_cast<Vector*>(call.parameter(1));
            rotation = *reinterpret_cast<Rotator*>(call.parameter(2));
        }
        return true;
    }

}
