#include "core/config.h"
#include "core/objects.h"
#include "core/vm.h"
#include "deusex/deusex.h"
#include "engine/actor.h"
#include "engine/decal.h"
#include "engine/latent.h"
#include "engine/props_consys.h"
#include "engine/props_deusex.h"
#include "engine/resources.h"
#include "engine/savegame.h"
#include "engine/world.h"
#include "extension/windows.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <random>
#include <unordered_map>

namespace dx {
    namespace {
        struct DeusExState {
            UObject* missionList = nullptr;
            UObject* mission = nullptr;
            UObject* levelInfo = nullptr;
        };

        DeusExState& state()
        {
            static DeusExState instance;
            return instance;
        }

        UObject* createObject(const char* path, UObject* outer)
        {
            UClass* cls = objects::findClass(path);
            if (!cls) {
                std::fprintf(stderr, "missing class %s\n", path);
                return nullptr;
            }
            return objects::newObject(cls, outer ? outer : objects::packageObject(Name("Transient")), Name(), 0);
        }

        uint8_t* field(UObject* object, const char* name)
        {
            if (!object) {
                return nullptr;
            }
            static std::unordered_map<const char*, Name> names;
            auto it = names.find(name);
            if (it == names.end()) {
                it = names.emplace(name, Name(name)).first;
            }
            return object->propertyAddress(it->second);
        }

        UObject* objectField(UObject* object, const char* name)
        {
            uint8_t* address = field(object, name);
            return address ? *reinterpret_cast<UObject**>(address) : nullptr;
        }

        std::string stringField(UObject* object, const char* name)
        {
            uint8_t* address = field(object, name);
            return address ? *reinterpret_cast<std::string*>(address) : std::string();
        }

        void bindConversations(UObject* self)
        {
            UObject* mission = state().mission;
            UClass* listItemClass = objects::findClass("ConSys.ConListItem");
            UObject* head = nullptr;
            for (UObject* item = objectField(self, "ConListItems"); item; item = objectField(item, "Next")) {
                UObject* bound = objectField(item, "con");
                if (bound && conversation::ownerRefCount(bound) > 0) {
                    conversation::ownerRefCount(bound)--;
                }
            }
            if (mission && listItemClass) {
                std::string names[2] = { stringField(self, "BindName"), stringField(self, "BarkBindName") };
                if (iequals(names[0], names[1])) {
                    names[1].clear();
                }
                for (const std::string& bindName : names) {
                    if (bindName.empty()) {
                        continue;
                    }
                    for (UObject* item = objectField(mission, "conversations"); item; item = objectField(item, "Next")) {
                        UObject* conversation = objectField(item, "ConObject");
                        if (!conversation) {
                            continue;
                        }
                        objects::ensureLoaded(conversation);
                        if (!iequals(stringField(conversation, "conOwnerName"), bindName)) {
                            continue;
                        }
                        conversation::ownerRefCount(conversation)++;
                        UObject* entry = objects::newObject(listItemClass, objects::packageObject(Name("Transient")), Name(), RF_Transient);
                        *reinterpret_cast<UObject**>(field(entry, "con")) = conversation;
                        *reinterpret_cast<UObject**>(field(entry, "Next")) = head;
                        head = entry;
                    }
                }
            }
            uint8_t* list = field(self, "ConListItems");
            if (list) {
                *reinterpret_cast<UObject**>(list) = head;
            }
        }

        void nativeConBindEvents(UObject* self, Frame& stack, void*)
        {
            vm::finish(stack);
            bindConversations(self);
        }

        struct AllianceExLayout {
            UClass* cls = nullptr;
            size_t offset = 0;
            int32_t arrayDim = 0;
            size_t elemSize = 0;
            size_t nameOffset = 0;
            size_t levelOffset = 0;
            size_t agitationOffset = 0;
            bool valid = false;
        };

        const AllianceExLayout& allianceExLayout(UObject* self)
        {
            static AllianceExLayout cached;
            if (cached.cls == self->cls && cached.valid) {
                return cached;
            }
            static std::unordered_map<UClass*, AllianceExLayout> cache;
            auto it = cache.find(self->cls);
            if (it != cache.end()) {
                cached = it->second;
                return cached;
            }
            AllianceExLayout layout;
            layout.cls = self->cls;
            static const Name nameAlliancesEx("AlliancesEx");
            UProperty* property = self->cls ? self->cls->findProperty(nameAlliancesEx) : nullptr;
            if (property && property->structType) {
                static const Name nameAllianceName("AllianceName");
                static const Name nameAllianceLevel("AllianceLevel");
                static const Name nameAgitationLevel("AgitationLevel");
                UProperty* nameProperty = property->structType->findProperty(nameAllianceName);
                UProperty* levelProperty = property->structType->findProperty(nameAllianceLevel);
                UProperty* agitationProperty = property->structType->findProperty(nameAgitationLevel);
                if (nameProperty && levelProperty && agitationProperty) {
                    layout.offset = property->offset;
                    layout.arrayDim = property->arrayDim;
                    layout.elemSize = property->elementSize();
                    layout.nameOffset = nameProperty->offset;
                    layout.levelOffset = levelProperty->offset;
                    layout.agitationOffset = agitationProperty->offset;
                    layout.valid = true;
                }
            }
            cached = layout;
            return cache.emplace(self->cls, layout).first->second;
        }

        uint8_t allianceType(UObject* self, Name alliance)
        {
            uint8_t result = 1;
            const AllianceExLayout& layout = allianceExLayout(self);
            if (layout.valid) {
                for (int32_t i = 0; i < layout.arrayDim; i++) {
                    const uint8_t* entry = self->data + layout.offset + static_cast<size_t>(i) * layout.elemSize;
                    if (*reinterpret_cast<const Name*>(entry + layout.nameOffset) != alliance) {
                        continue;
                    }
                    float level = *reinterpret_cast<const float*>(entry + layout.levelOffset);
                    float agitation = *reinterpret_cast<const float*>(entry + layout.agitationOffset);
                    if (level < 0.0f || agitation >= 1.0f) {
                        result = 2;
                    } else if (level > 0.0f) {
                        result = 0;
                    }
                    break;
                }
            }
            if (scriptedpawn::bLikesNeutral(self) && result == 1) {
                result = 0;
            }
            if (scriptedpawn::bReverseAlliances(self)) {
                if (result == 0) {
                    return 2;
                }
                if (result == 2) {
                    return 0;
                }
            }
            return result;
        }

        uint8_t pawnAllianceType(UObject* self, UObject* other)
        {
            UClass* scripted = engineClasses().scriptedPawn;
            if (other && scripted && other->isA(scripted)) {
                if (allianceType(other, pawn::Alliance(self)) == 2) {
                    return 2;
                }
            }
            return other ? allianceType(self, pawn::Alliance(other)) : 1;
        }

        bool isValidEnemyHelper(UObject* self, UObject* enemy, bool checkAlliance)
        {
            bool valid = enemy && enemy != self && !enemy->destroyed && isPawn(enemy) && pawn::Health(enemy) > 0 && !actor::bDeleteMe(enemy);
            if (valid) {
                uint8_t* detectable = field(enemy, "bDetectable");
                if (detectable && !*reinterpret_cast<uint32_t*>(detectable)) {
                    valid = false;
                }
                uint8_t* ignore = field(enemy, "bIgnore");
                if (ignore && *reinterpret_cast<uint32_t*>(ignore)) {
                    valid = false;
                }
            }
            if (valid && checkAlliance) {
                valid = pawnAllianceType(self, enemy) == 2;
            }
            return valid;
        }

        void nativeGetAllianceType(UObject* self, Frame& stack, void* result)
        {
            Name alliance = vm::get<Name>(stack);
            vm::finish(stack);
            vm::ret<uint8_t>(result, allianceType(self, alliance));
        }

        void nativeGetPawnAllianceType(UObject* self, Frame& stack, void* result)
        {
            UObject* other = vm::get<UObject*>(stack);
            vm::finish(stack);
            vm::ret<uint8_t>(result, pawnAllianceType(self, other));
        }

        void nativeIsValidEnemy(UObject* self, Frame& stack, void* result)
        {
            UObject* enemy = vm::get<UObject*>(stack);
            bool checkAlliance = vm::getBoolOpt(stack, true);
            vm::finish(stack);
            vm::retBool(result, isValidEnemyHelper(self, enemy, checkAlliance));
        }

        void nativeAddCarcass(UObject* self, Frame& stack, void*)
        {
            Name carcass = vm::get<Name>(stack);
            vm::finish(stack);
            int32_t& count = scriptedpawn::NumCarcasses(self);
            for (int32_t i = 0; i < count; i++) {
                if (scriptedpawn::Carcasses(self, i) == carcass) {
                    return;
                }
            }
            if (count < 4) {
                scriptedpawn::Carcasses(self, count) = carcass;
                count++;
            }
        }

        void nativeHaveSeenCarcass(UObject* self, Frame& stack, void* result)
        {
            Name carcass = vm::get<Name>(stack);
            vm::finish(stack);
            bool seen = false;
            for (int32_t i = 0; i < scriptedpawn::NumCarcasses(self); i++) {
                if (scriptedpawn::Carcasses(self, i) == carcass) {
                    seen = true;
                }
            }
            vm::retBool(result, seen);
        }

        void nativeCreateObject(Frame& stack, void* result, const char* path, UObject* outer)
        {
            vm::finish(stack);
            vm::ret<UObject*>(result, createObject(path, outer));
        }

        void nativeCreateDumpLocation(UObject* self, Frame& stack, void* result)
        {
            nativeCreateObject(stack, result, "DeusEx.DumpLocation", self);
        }

        void nativeCreateDataVaultImageNote(UObject* self, Frame& stack, void* result)
        {
            nativeCreateObject(stack, result, "DeusEx.DataVaultImageNote", self);
        }

        void nativeCreateGameDirectory(UObject* self, Frame& stack, void* result)
        {
            nativeCreateObject(stack, result, "DeusEx.GameDirectory", self);
        }

        void nativeCreateLog(UObject* self, Frame& stack, void* result)
        {
            nativeCreateObject(stack, result, "DeusEx.DeusExLog", self);
        }

        void nativeCreateHistoryEvent(UObject* self, Frame& stack, void* result)
        {
            nativeCreateObject(stack, result, "ConSys.ConHistoryEvent", self);
        }

        void nativeCreateHistory(UObject* self, Frame& stack, void* result)
        {
            nativeCreateObject(stack, result, "ConSys.ConHistory", self);
        }

        void nativeSetBoolFlagFromString(UObject* self, Frame& stack, void* result)
        {
            std::string flagName = vm::get<std::string>(stack);
            bool value = vm::getBool(stack);
            vm::finish(stack);
            Name flag(flagName);
            UObject* flagBase = objectField(self, "FlagBase");
            if (flagBase) {
                vm::Call call(flagBase, Name("SetBool"));
                if (call.valid()) {
                    call.n(flag).b(value).run();
                }
            }
            vm::ret<Name>(result, flag);
        }

        void nativeGetDeusExVersion(UObject*, Frame& stack, void* result)
        {
            vm::finish(stack);
            Ini manifest;
            manifest.load(objects::gameRoot() / "System" / "Manifest.ini");
            std::string product = manifest.get("Setup", "MasterProduct").value_or("");
            if (manifest.get(product, "Version").value_or("") == "1002f_DEMO") {
                vm::ret<std::string>(result, "Mon Jun 12 11:43:26 2000 v1.002f_DEMO");
            } else {
                vm::ret<std::string>(result, "Mon Mar 19 12:06:14 2001 v1.112fm");
            }
        }

        void nativeSaveGame(UObject*, Frame& stack, void*)
        {
            int32_t index = vm::get<int32_t>(stack);
            std::string description = vm::getOpt<std::string>(stack, std::string());
            vm::finish(stack);
            if (World::current) {
                savegame::saveGame(*World::current, index, description);
            }
        }

        void nativeDeleteSaveGameFiles(UObject*, Frame& stack, void*)
        {
            std::string directory = vm::getOpt<std::string>(stack, std::string());
            vm::finish(stack);
            if (directory.empty()) {
                savegame::deleteCurrent();
                return;
            }
            std::filesystem::path target = std::filesystem::path(directory).lexically_normal();
            std::filesystem::path root = savegame::saveRoot().lexically_normal();
            auto mismatch = std::mismatch(root.begin(), root.end(), target.begin(), target.end());
            if (mismatch.first == root.end() && target != root) {
                std::error_code error;
                std::filesystem::remove_all(target, error);
            }
        }

        struct DirectoryListing {
            uint8_t type = 0;
            std::string filter;
            std::vector<std::string> entries;
        };

        std::unordered_map<UObject*, DirectoryListing>& listings()
        {
            static std::unordered_map<UObject*, DirectoryListing> instance;
            return instance;
        }

        int32_t clampToInt(uint64_t value)
        {
            return value > static_cast<uint64_t>(INT_MAX) ? INT_MAX : static_cast<int32_t>(value);
        }

        void nativeGetGameDirectory(UObject* self, Frame& stack, void*)
        {
            vm::finish(stack);
            DirectoryListing& listing = listings()[self];
            listing.entries.clear();
            if (listing.type == 1) {
                for (int32_t index : savegame::slotIndices()) {
                    listing.entries.push_back(savegame::slotDirectory(index).filename().string());
                }
                return;
            }
            std::string filter = listing.filter;
            filter.erase(std::remove(filter.begin(), filter.end(), '*'), filter.end());
            for (const std::filesystem::path& path : objects::packageFiles(".dx")) {
                std::string name = path.filename().string();
                if (filter.empty() || name.find(filter) != std::string::npos) {
                    listing.entries.push_back(name);
                }
            }
            std::sort(listing.entries.begin(), listing.entries.end());
        }

        void nativeGetNewSaveFileIndex(UObject*, Frame& stack, void* result)
        {
            vm::finish(stack);
            vm::ret<int32_t>(result, savegame::newSlotIndex());
        }

        void nativeGenerateNewSaveFilename(UObject*, Frame& stack, void* result)
        {
            int32_t index = vm::getOpt<int32_t>(stack, 0);
            vm::finish(stack);
            vm::ret<std::string>(result, savegame::slotDirectory(index > 0 ? index : savegame::newSlotIndex()).string());
        }

        void nativeGetDirCount(UObject* self, Frame& stack, void* result)
        {
            vm::finish(stack);
            vm::ret<int32_t>(result, static_cast<int32_t>(listings()[self].entries.size()));
        }

        void nativeGetDirFilename(UObject* self, Frame& stack, void* result)
        {
            int32_t index = vm::get<int32_t>(stack);
            vm::finish(stack);
            const std::vector<std::string>& entries = listings()[self].entries;
            vm::ret<std::string>(result, index >= 0 && static_cast<size_t>(index) < entries.size() ? entries[static_cast<size_t>(index)] : std::string());
        }

        void nativeSetDirType(UObject* self, Frame& stack, void*)
        {
            uint8_t type = vm::get<uint8_t>(stack);
            vm::finish(stack);
            listings()[self].type = type;
            gamedirectory::gameDirectoryType(self) = type;
        }

        void nativeSetDirFilter(UObject* self, Frame& stack, void*)
        {
            std::string filter = vm::get<std::string>(stack);
            vm::finish(stack);
            listings()[self].filter = filter;
            gamedirectory::currentFilter(self) = filter;
        }

        void nativeGetSaveInfo(UObject*, Frame& stack, void* result)
        {
            int32_t index = vm::get<int32_t>(stack);
            vm::finish(stack);
            vm::ret<UObject*>(result, savegame::readSaveInfo(index));
        }

        void nativeGetSaveInfoFromDirectoryIndex(UObject* self, Frame& stack, void* result)
        {
            int32_t index = vm::get<int32_t>(stack);
            vm::finish(stack);
            const std::vector<std::string>& entries = listings()[self].entries;
            UObject* info = nullptr;
            if (index >= 0 && static_cast<size_t>(index) < entries.size() && entries[static_cast<size_t>(index)].size() > 4) {
                info = savegame::readSaveInfo(std::atoi(entries[static_cast<size_t>(index)].c_str() + 4));
            }
            vm::ret<UObject*>(result, info);
        }

        void nativeGetTempSaveInfo(UObject* self, Frame& stack, void* result)
        {
            vm::finish(stack);
            UObject*& temporary = gamedirectory::tempSaveInfo(self);
            if (!temporary) {
                temporary = createObject("DeusEx.DeusExSaveInfo", nullptr);
            }
            vm::ret<UObject*>(result, temporary);
        }

        void nativeGetSaveFreeSpace(UObject*, Frame& stack, void* result)
        {
            vm::finish(stack);
            std::error_code error;
            std::filesystem::space_info space = std::filesystem::space(savegame::saveRoot(), error);
            vm::ret<int32_t>(result, error ? 0 : clampToInt(space.available / 1024));
        }

        void nativeGetSaveDirectorySize(UObject*, Frame& stack, void* result)
        {
            int32_t index = vm::get<int32_t>(stack);
            vm::finish(stack);
            vm::ret<int32_t>(result, clampToInt(savegame::slotSize(index) / 1024));
        }

        void nativeUnloadTexture(UObject*, Frame& stack, void*)
        {
            vm::get<UObject*>(stack);
            vm::finish(stack);
        }

        void nativeUpdateTimeStamp(UObject* self, Frame& stack, void*)
        {
            vm::finish(stack);
            std::time_t now = std::time(nullptr);
            std::tm local = *std::localtime(&now);
            auto set = [self](const char* name, int32_t value) {
                uint8_t* address = field(self, name);
                if (address) {
                    *reinterpret_cast<int32_t*>(address) = value;
                }
            };
            set("Year", local.tm_year + 1900);
            set("Month", local.tm_mon + 1);
            set("Day", local.tm_mday);
            set("Hour", local.tm_hour);
            set("Minute", local.tm_min);
            set("Second", local.tm_sec);
        }

        void nativeZeroInt(UObject*, Frame& stack, void* result)
        {
            while (*stack.code != vm::EX_EndFunctionParms) {
                stack.step(stack.object, nullptr);
            }
            vm::finish(stack);
            vm::ret<int32_t>(result, 0);
        }

        void nativeFalse(UObject*, Frame& stack, void* result)
        {
            while (*stack.code != vm::EX_EndFunctionParms) {
                stack.step(stack.object, nullptr);
            }
            vm::finish(stack);
            vm::retBool(result, false);
        }

        void nativeEmptyString(UObject*, Frame& stack, void* result)
        {
            while (*stack.code != vm::EX_EndFunctionParms) {
                stack.step(stack.object, nullptr);
            }
            vm::finish(stack);
            vm::ret<std::string>(result, std::string());
        }

        float particleRandom()
        {
            static std::mt19937 engine(4242);
            return std::uniform_real_distribution<float>(0.0f, 1.0f)(engine);
        }

        struct ElementLayout {
            UProperty* array = nullptr;
            std::unordered_map<std::string, size_t> members;

            uint8_t* element(UObject* object, int32_t index) const
            {
                return object->data + array->offset + static_cast<size_t>(index) * array->elementSize();
            }

            template <typename T>
            T& at(UObject* object, int32_t index, const char* member) const
            {
                return *reinterpret_cast<T*>(element(object, index) + members.at(member));
            }
        };

        const ElementLayout& elementLayout(UObject* object, const char* arrayName)
        {
            static std::unordered_map<UClass*, std::unordered_map<std::string, ElementLayout>> cache;
            ElementLayout& layout = cache[object->cls][arrayName];
            if (!layout.array) {
                layout.array = object->cls->findProperty(Name(arrayName));
                for (UProperty* member : layout.array->structType->properties) {
                    layout.members[member->name.str()] = member->offset;
                }
            }
            return layout;
        }

        void deleteParticle(UObject* iterator, int32_t index)
        {
            const ElementLayout& particles = elementLayout(iterator, "Particles");
            if (index >= 0 && index < particles.array->arrayDim && particles.at<uint32_t>(iterator, index, "bActive")) {
                particles.at<uint32_t>(iterator, index, "bActive") = 0;
                particleiterator::nextFreeParticle(iterator) = index;
            }
        }

        void nativeUpdateParticles(UObject* self, Frame& stack, void*)
        {
            float deltaTime = vm::get<float>(stack);
            vm::finish(stack);
            const ElementLayout& particles = elementLayout(self, "Particles");
            bool noneActive = true;
            float ownerLifeSpan = particleiterator::OwnerLifeSpan(self);
            float ownerDrawScale = particleiterator::OwnerDrawScale(self);
            for (int32_t i = 0; i < particles.array->arrayDim; i++) {
                if (!particles.at<uint32_t>(self, i, "bActive")) {
                    continue;
                }
                float& lifeSpan = particles.at<float>(self, i, "LifeSpan");
                if (lifeSpan > 0) {
                    lifeSpan -= deltaTime;
                    if (lifeSpan <= 0) {
                        lifeSpan = -1.0f;
                    }
                }
                if (lifeSpan < 0) {
                    deleteParticle(self, i);
                    continue;
                }
                noneActive = false;
                const Vector& initVel = particles.at<Vector>(self, i, "initVel");
                Vector& velocity = particles.at<Vector>(self, i, "Velocity");
                velocity.x = (initVel.x + 2.0f) - particleRandom() * 5.0f;
                velocity.y = (initVel.y + 2.0f) - particleRandom() * 5.0f;
                if (particleiterator::bOwnerUsesGravity(self)) {
                    velocity.z = velocity.z + deltaTime * particleiterator::OwnerZoneGravity(self) * 0.2f;
                } else {
                    velocity.z = initVel.z + (particleRandom() * 0.2f + 0.9f) * ((ownerLifeSpan - lifeSpan) * particleiterator::OwnerRiseRate(self));
                }
                float& drawScale = particles.at<float>(self, i, "DrawScale");
                if (particleiterator::bOwnerScales(self)) {
                    drawScale = std::clamp((ownerLifeSpan - lifeSpan + 1.0f) * ownerDrawScale, 0.01f, 3.0f);
                } else {
                    drawScale = ownerDrawScale;
                }
                particles.at<float>(self, i, "ScaleGlow") = particleiterator::bOwnerFades(self) ? lifeSpan / ownerLifeSpan : 1.0f;
                Vector& location = particles.at<Vector>(self, i, "Location");
                location = location + velocity * deltaTime;
            }
            if (UObject* proxy = particleiterator::proxy(self)) {
                actor::bHidden(proxy) = noneActive ? 1 : 0;
            }
        }

        UObject* particleCurrentItem(World& world, UObject* iterator, int32_t index)
        {
            const ElementLayout& particles = elementLayout(iterator, "Particles");
            UObject* proxy = particleiterator::proxy(iterator);
            if (proxy && index >= 0 && index < particles.array->arrayDim && particles.at<uint32_t>(iterator, index, "bActive")) {
                actor::DrawScale(proxy) = particles.at<float>(iterator, index, "DrawScale");
                actor::ScaleGlow(proxy) = particles.at<float>(iterator, index, "ScaleGlow");
                if (world.farMoveActor(proxy, particles.at<Vector>(iterator, index, "Location"), false, false)) {
                    return proxy;
                }
                deleteParticle(iterator, index);
            }
            return iterator->outer;
        }

        UObject* laserCurrentItem(World& world, UObject* iterator, int32_t index, int32_t maxItems)
        {
            UObject* proxy = *reinterpret_cast<UObject**>(field(iterator, "proxy"));
            if (!proxy) {
                return iterator->outer;
            }
            const ElementLayout& beams = elementLayout(iterator, "Beams");
            int32_t end = 0;
            int32_t selected = 0;
            for (int32_t b = 0; b < beams.array->arrayDim; b++) {
                if (beams.at<uint32_t>(iterator, b, "bActive")) {
                    end += beams.at<int32_t>(iterator, b, "numSegments");
                    if (index < end) {
                        selected = b;
                        break;
                    }
                }
            }
            int32_t segments = beams.at<int32_t>(iterator, selected, "numSegments");
            float t = std::clamp(1.0f - static_cast<float>(end - index) / static_cast<float>(segments), 0.0f, 1.0f);
            Rotator rotation = beams.at<Rotator>(iterator, selected, "Rotation");
            Vector point = beams.at<Vector>(iterator, selected, "Location") + rotationVector(rotation) * (t * beams.at<float>(iterator, selected, "Length"));
            Vector& prevLoc = *reinterpret_cast<Vector*>(field(iterator, "prevLoc"));
            Vector& prevRand = *reinterpret_cast<Vector*>(field(iterator, "prevRand"));
            if (*reinterpret_cast<uint32_t*>(field(iterator, "bRandomBeam"))) {
                Vector v;
                do {
                    v = { 2.0f * particleRandom() - 1.0f, 2.0f * particleRandom() - 1.0f, 2.0f * particleRandom() - 1.0f };
                } while (v.sizeSquared() > 1.0f);
                Vector n = v / v.size();
                point = point + n + prevRand;
                Vector q = (point - prevLoc) + point;
                rotation = vectorRotation(prevLoc - q);
                prevLoc = q;
                prevRand = n;
            }
            CheckResult hit;
            world.farMoveActor(proxy, point, false, false);
            world.moveActor(proxy, {}, rotation, hit, false, false, false, false);
            Vector& savedLoc = *reinterpret_cast<Vector*>(field(iterator, "savedLoc"));
            Rotator& savedRot = *reinterpret_cast<Rotator*>(field(iterator, "savedRot"));
            int32_t& nextItem = *reinterpret_cast<int32_t*>(field(iterator, "nextItem"));
            if (savedLoc == actor::Location(iterator->outer) && static_cast<float>(nextItem) / static_cast<float>(maxItems) > particleRandom()) {
                savedLoc = point;
                savedRot = rotation;
            }
            if (++nextItem == maxItems) {
                world.farMoveActor(proxy, savedLoc, false, false);
                world.moveActor(proxy, {}, savedRot, hit, false, false, false, false);
            }
            return proxy;
        }

        void nativeNothing(UObject*, Frame& stack, void*)
        {
            while (*stack.code != vm::EX_EndFunctionParms) {
                stack.step(stack.object, nullptr);
            }
            vm::finish(stack);
        }

        void nativeGenerateSaveFilename(UObject*, Frame& stack, void* result)
        {
            int32_t index = vm::getOpt<int32_t>(stack, 0);
            vm::finish(stack);
            vm::ret<std::string>(result, savegame::slotDirectory(index).string());
        }

        void linkConversations()
        {
            UObject* mission = state().mission;
            if (!mission) {
                return;
            }
            for (UObject* item = objectField(mission, "conversations"); item; item = objectField(item, "Next")) {
                UObject* conversation = objectField(item, "ConObject");
                if (!conversation) {
                    continue;
                }
                objects::ensureLoaded(conversation);
                conversation::ownerRefCount(conversation) = 0;
                uint8_t* eventList = field(conversation, "eventList");
                if (!eventList) {
                    continue;
                }
                UObject*& head = *reinterpret_cast<UObject**>(eventList);
                auto isComment = [](UObject* event) {
                    if (!event) {
                        return false;
                    }
                    uint8_t* type = field(event, "eventType");
                    return type && *type == 17;
                };
                while (head && isComment(head)) {
                    head = objectField(head, "nextEvent");
                }
                for (UObject* event = head; event; event = objectField(event, "nextEvent")) {
                    objects::ensureLoaded(event);
                    uint8_t* next = field(event, "nextEvent");
                    while (next && isComment(*reinterpret_cast<UObject**>(next))) {
                        *reinterpret_cast<UObject**>(next) = objectField(*reinterpret_cast<UObject**>(next), "nextEvent");
                    }
                    uint8_t* giveObject = field(event, "giveObject");
                    uint8_t* checkObject = field(event, "checkObject");
                    uint8_t* objectName = field(event, "ObjectName");
                    if (!objectName) {
                        continue;
                    }
                    std::string className = *reinterpret_cast<std::string*>(objectName);
                    if (className.empty()) {
                        continue;
                    }
                    UClass* cls = className.rfind("NK_", 0) == 0 ? nullptr : objects::findClass("DeusEx." + className);
                    if (giveObject) {
                        *reinterpret_cast<UObject**>(giveObject) = cls;
                    }
                    if (checkObject) {
                        *reinterpret_cast<UObject**>(checkObject) = cls;
                    }
                }
            }
        }
    }

    namespace deusex {
        bool renderIterate(World& world, UObject* owner, const std::function<void(UObject* item)>& emit)
        {
            UObject* cls = actor::RenderIteratorClass(owner);
            UObject*& iterator = actor::RenderInterface(owner);
            if (iterator && iterator->destroyed) {
                iterator = nullptr;
            }
            if (cls && !iterator) {
                iterator = objects::newObject(cast<UClass>(cls), owner, Name(), RF_Transient);
            } else if (!cls && iterator) {
                objects::destroyObject(iterator);
                iterator = nullptr;
            }
            if (!iterator) {
                return false;
            }
            UObject* player = world.player();
            static const Name nameInit("Init");
            vm::Call init(iterator, nameInit);
            if (init.valid()) {
                init.obj(player).run();
            }
            *reinterpret_cast<UObject**>(field(iterator, "Observer")) = player;
            static const Name nameParticleIterator("ParticleIterator");
            static const Name nameLaserIterator("LaserIterator");
            int32_t& index = *reinterpret_cast<int32_t*>(field(iterator, "Index"));
            int32_t& maxItems = *reinterpret_cast<int32_t*>(field(iterator, "MaxItems"));
            for (index = 0; index < maxItems; index++) {
                UObject* item = iterator->outer;
                if (iterator->isA(nameParticleIterator)) {
                    item = particleCurrentItem(world, iterator, index);
                } else if (iterator->isA(nameLaserIterator)) {
                    item = laserCurrentItem(world, iterator, index, maxItems);
                }
                emit(item);
            }
            return true;
        }

        namespace {
            bool callBool(vm::Call& call)
            {
                call.run();
                return call.returnValue() && *reinterpret_cast<uint32_t*>(call.returnValue()) != 0;
            }

            void nativeIncapacitatedTakeDamage(UObject* self, Frame& stack, void*)
            {
                int32_t damage = vm::get<int32_t>(stack);
                UObject* instigatedBy = vm::get<UObject*>(stack);
                Vector hitLocation = vm::get<Vector>(stack);
                Vector momentum = vm::get<Vector>(stack);
                Name damageType = vm::get<Name>(stack);
                vm::finish(stack);
                static const Name nameTakeDamageBase("TakeDamageBase");
                vm::Call(self, nameTakeDamageBase).i(damage).obj(instigatedBy).v(hitLocation).v(momentum).n(damageType).b(true).run();
            }

            void nativeIncapacitatedReactToInjury(UObject* self, Frame& stack, void*)
            {
                UObject* instigatedBy = vm::get<UObject*>(stack);
                Name damageType = vm::get<Name>(stack);
                uint8_t hitPos = vm::get<uint8_t>(stack);
                vm::finish(stack);
                static const Name nameTearGas("TearGas");
                static const Name nameHalonGas("HalonGas");
                static const Name nameStunned("Stunned");
                if (damageType == nameTearGas || damageType == nameHalonGas || damageType == nameStunned || pawn::Health(self) <= 0) {
                    return;
                }
                if (instigatedBy && (scriptedpawn::bLookingForInjury(self) || scriptedpawn::bLookingForIndirectInjury(self))) {
                    static const Name nameShouldReact("ShouldReactToInjuryType");
                    static const Name nameIncreaseAgitation("IncreaseAgitation");
                    static const Name nameIncreaseFear("IncreaseFear");
                    static const Name nameSetEnemy("SetEnemy");
                    static const Name nameSetDistressTimer("SetDistressTimer");
                    static const Name nameSetNextState("SetNextState");
                    static const Name nameIsFearful("IsFearful");
                    static const Name nameHandlingEnemy("HandlingEnemy");
                    static const Name nameFleeing("Fleeing");
                    vm::Call hate(self, nameShouldReact);
                    hate.n(damageType).b(scriptedpawn::bHateInjury(self) != 0).b(scriptedpawn::bHateIndirectInjury(self) != 0);
                    bool hateThisInjury = callBool(hate);
                    vm::Call fear(self, nameShouldReact);
                    fear.n(damageType).b(scriptedpawn::bFearInjury(self) != 0).b(scriptedpawn::bFearIndirectInjury(self) != 0);
                    bool fearThisInjury = callBool(fear);
                    if (hateThisInjury) {
                        vm::Call(self, nameIncreaseAgitation).obj(instigatedBy).run();
                    }
                    if (fearThisInjury) {
                        vm::Call(self, nameIncreaseFear).obj(instigatedBy).f(2.0f).run();
                    }
                    vm::Call enemy(self, nameSetEnemy);
                    enemy.obj(instigatedBy);
                    if (callBool(enemy)) {
                        vm::Call(self, nameSetDistressTimer).run();
                        vm::Call(self, nameSetNextState).n(nameHandlingEnemy).run();
                    } else {
                        vm::Call fearful(self, nameIsFearful);
                        if (fearThisInjury && callBool(fearful)) {
                            vm::Call(self, nameSetDistressTimer).run();
                            vm::Call(self, nameSetEnemy).obj(instigatedBy).skip().b(true).run();
                            vm::Call(self, nameSetNextState).n(nameFleeing).run();
                        }
                    }
                }
                if (hitPos != 0) {
                    static const Name namePlayTakingHit("PlayTakingHit");
                    vm::Call(self, namePlayTakingHit).byte(hitPos).run();
                    scriptedpawn::TakeHitTimer(self) = 2.0f;
                }
            }

            bool vanillaFixes = false;

            void overrideStateFunction(UClass* cls, const char* stateName, const char* functionName, NativeFunction native)
            {
                UState* state = cls->findState(Name(stateName));
                UFunction* function = state ? state->findStateFunction(Name(functionName)) : nullptr;
                if (function) {
                    function->scriptOverride = native;
                }
            }

            UFunction* hudConfigurationChanged = nullptr;

            void nativeHudConfigurationChanged(UObject* self, Frame& stack, void*)
            {
                vm::finish(stack);
                NativeFunction native = hudConfigurationChanged->scriptOverride;
                hudConfigurationChanged->scriptOverride = nullptr;
                vm::Call(self, hudConfigurationChanged->name).run();
                hudConfigurationChanged->scriptOverride = native;
                extension::UWindow* hud = cast<extension::UWindow>(self);
                uint8_t* crossAddress = self->propertyAddress(Name("cross"));
                extension::UWindow* cross = crossAddress ? cast<extension::UWindow>(*reinterpret_cast<UObject**>(crossAddress)) : nullptr;
                if (!hud || !cross) {
                    return;
                }
                float centerX = std::floor(hud->width() * 0.5f) - 1.0f;
                float centerY = std::floor(hud->height() * 0.5f) - 1.0f;
                float crossX = centerX - std::floor((cross->width() - 1.0f) * 0.5f);
                float crossY = centerY - std::floor((cross->height() - 1.0f) * 0.5f);
                cross->configureChild(crossX, crossY, cross->width(), cross->height());
            }

            void alignCrosshair()
            {
                UClass* hudClass = objects::findClass("DeusEx.DeusExHUD");
                UFunction* function = hudClass ? hudClass->findFunction(Name("ConfigurationChanged")) : nullptr;
                if (!function || function->outer != hudClass) {
                    return;
                }
                hudConfigurationChanged = function;
                function->scriptOverride = nativeHudConfigurationChanged;
            }

            UFunction* scopeDrawWindow = nullptr;

            void nativeScopeDrawWindow(UObject* self, Frame& stack, void*)
            {
                UObject* gcObject = vm::get<UObject*>(stack);
                vm::finish(stack);
                extension::UWindow* view = cast<extension::UWindow>(self);
                extension::UGC* gc = cast<extension::UGC>(gcObject);
                if (!view || !gc) {
                    return;
                }
                float width = view->width();
                float height = view->height();
                float scale = std::max(std::min(width / 640.0f, height / 480.0f), 1.0f);
                float bleedLeft = gc->bleedLeft;
                float bleedRight = gc->bleedRight;
                float bleedEdge = gc->bleedEdge;
                view->width() = width / scale;
                view->height() = height / scale;
                gc->drawScale = scale;
                gc->bleedLeft = bleedLeft / scale;
                gc->bleedRight = bleedRight / scale;
                gc->bleedEdge = std::floor(bleedEdge / scale);
                NativeFunction native = scopeDrawWindow->scriptOverride;
                scopeDrawWindow->scriptOverride = nullptr;
                vm::Call call(self, scopeDrawWindow->name);
                call.obj(gcObject);
                call.run();
                scopeDrawWindow->scriptOverride = native;
                gc->drawScale = 1;
                gc->bleedLeft = bleedLeft;
                gc->bleedRight = bleedRight;
                gc->bleedEdge = bleedEdge;
                view->width() = width;
                view->height() = height;
            }

            void scaleScopeView()
            {
                UClass* scopeClass = objects::findClass("DeusEx.DeusExScopeView");
                UFunction* function = scopeClass ? scopeClass->findFunction(Name("DrawWindow")) : nullptr;
                if (!function || function->outer != scopeClass) {
                    return;
                }
                scopeDrawWindow = function;
                function->scriptOverride = nativeScopeDrawWindow;
            }

            void resumeIncapacitatedAnim(UObject* pawn)
            {
                if (!vanillaFixes || !pawn->stateFrame || pawn->stateFrame->latentAction != latent::Sleep || !actor::bAnimFinished(pawn) || actor::bAnimLoop(pawn)) {
                    return;
                }
                static const Name nameStunned("Stunned");
                static const Name nameRubbingEyes("RubbingEyes");
                static const Name namePlayStunned("PlayStunned");
                static const Name namePlayRubbingEyes("PlayRubbingEyes");
                Name state = vm::stateName(pawn);
                if (state == nameStunned) {
                    vm::Call(pawn, namePlayStunned).run();
                } else if (state == nameRubbingEyes) {
                    vm::Call(pawn, namePlayRubbingEyes).run();
                }
            }
        }

        bool scriptedPawnTick(World& world, UObject* pawn, float deltaSeconds)
        {
            float lastRendered = std::max(world.timeSeconds - actor::LastRenderTime(pawn), 0.0f);
            if (scriptedpawn::bDisappear(pawn) && lastRendered > 5.0f) {
                world.destroy(pawn);
                return false;
            }
            float& prePivotTime = scriptedpawn::PrePivotTime(pawn);
            if (prePivotTime > 0 && deltaSeconds < prePivotTime) {
                actor::PrePivot(pawn) = actor::PrePivot(pawn) + (scriptedpawn::DesiredPrePivot(pawn) - actor::PrePivot(pawn)) * deltaSeconds / prePivotTime;
                prePivotTime -= deltaSeconds;
            } else {
                actor::PrePivot(pawn) = scriptedpawn::DesiredPrePivot(pawn);
                prePivotTime = 0;
            }
            resumeIncapacitatedAnim(pawn);
            bool lowPriority = !(scriptedpawn::bTickVisibleOnly(pawn) && actor::DistanceFromPlayer(pawn) > 1200.0f);

            auto decrement = [deltaSeconds](float& timer) {
                timer = std::max(timer - deltaSeconds, 0.0f);
            };
            auto sustainDecay = [deltaSeconds](float& timer, float rate) {
                float decay = 0;
                if (timer > 0) {
                    if (timer < deltaSeconds) {
                        decay = (1.0f - timer / deltaSeconds) * deltaSeconds * rate;
                        timer = 0;
                    } else {
                        timer -= deltaSeconds;
                    }
                } else {
                    decay = deltaSeconds * rate;
                }
                return decay;
            };

            decrement(scriptedpawn::AgitationCheckTimer(pawn));
            float agitationDecay = sustainDecay(scriptedpawn::AgitationTimer(pawn), scriptedpawn::AgitationDecayRate(pawn));
            if (scriptedpawn::bAlliancesChanged(pawn) && agitationDecay > 0) {
                scriptedpawn::bAlliancesChanged(pawn) = 0;
                static UClass* cachedAlliancesCls = nullptr;
                static UProperty* cachedArrayProp = nullptr;
                static UProperty* cachedNameProp = nullptr;
                static UProperty* cachedAgitationProp = nullptr;
                static UProperty* cachedPermanentProp = nullptr;
                if (pawn->cls != cachedAlliancesCls) {
                    cachedAlliancesCls = pawn->cls;
                    static const Name nameAlliancesEx("AlliancesEx");
                    static const Name nameAllianceName("AllianceName");
                    static const Name nameAgitationLevel("AgitationLevel");
                    static const Name namePermanent("bPermanent");
                    cachedArrayProp = cachedAlliancesCls ? cachedAlliancesCls->findProperty(nameAlliancesEx) : nullptr;
                    if (cachedArrayProp && cachedArrayProp->structType) {
                        cachedNameProp = cachedArrayProp->structType->findProperty(nameAllianceName);
                        cachedAgitationProp = cachedArrayProp->structType->findProperty(nameAgitationLevel);
                        cachedPermanentProp = cachedArrayProp->structType->findProperty(namePermanent);
                    } else {
                        cachedNameProp = nullptr;
                        cachedAgitationProp = nullptr;
                        cachedPermanentProp = nullptr;
                    }
                }
                UProperty* property = cachedArrayProp;
                if (property && property->structType) {
                    UProperty* nameProperty = cachedNameProp;
                    UProperty* agitationProperty = cachedAgitationProp;
                    UProperty* permanentProperty = cachedPermanentProp;
                    for (int32_t i = 0; i < property->arrayDim; i++) {
                        uint8_t* entry = pawn->data + property->offset + static_cast<size_t>(i) * property->elementSize();
                        float& agitation = *reinterpret_cast<float*>(entry + agitationProperty->offset);
                        bool permanent = *reinterpret_cast<uint32_t*>(entry + permanentProperty->offset) != 0;
                        if (*reinterpret_cast<Name*>(entry + nameProperty->offset) != Name() && !permanent && agitation > 0) {
                            scriptedpawn::bAlliancesChanged(pawn) = 1;
                            agitation = std::max(agitation - agitationDecay, 0.0f);
                        }
                    }
                }
            }
            float fearDecay = sustainDecay(scriptedpawn::FearTimer(pawn), scriptedpawn::FearDecayRate(pawn));
            scriptedpawn::FearLevel(pawn) = std::max(scriptedpawn::FearLevel(pawn) - fearDecay, 0.0f);

            decrement(scriptedpawn::AlarmTimer(pawn));
            if (pawn::Weapon(pawn)) {
                scriptedpawn::WeaponTimer(pawn) += deltaSeconds;
            } else {
                scriptedpawn::WeaponTimer(pawn) = 0;
            }
            decrement(scriptedpawn::FireTimer(pawn));
            decrement(scriptedpawn::SpecialTimer(pawn));
            if (pawn::Weapon(pawn)) {
                scriptedpawn::ReloadTimer(pawn) -= deltaSeconds;
            } else {
                scriptedpawn::ReloadTimer(pawn) = 0;
            }
            decrement(scriptedpawn::AvoidWallTimer(pawn));
            decrement(scriptedpawn::AvoidBumpTimer(pawn));
            decrement(scriptedpawn::ObstacleTimer(pawn));
            decrement(scriptedpawn::CloakEMPTimer(pawn));
            decrement(scriptedpawn::TakeHitTimer(pawn));
            decrement(scriptedpawn::CarcassCheckTimer(pawn));
            float& potentialEnemyTimer = scriptedpawn::PotentialEnemyTimer(pawn);
            potentialEnemyTimer -= deltaSeconds;
            if (potentialEnemyTimer <= 0) {
                potentialEnemyTimer = 0;
                scriptedpawn::PotentialEnemyAlliance(pawn) = Name();
            }
            decrement(scriptedpawn::BeamCheckTimer(pawn));
            decrement(scriptedpawn::FutzTimer(pawn));
            decrement(scriptedpawn::PlayerAgitationTimer(pawn));
            float& distressTimer = scriptedpawn::DistressTimer(pawn);
            if (distressTimer >= 0) {
                distressTimer += deltaSeconds;
                if (distressTimer > scriptedpawn::FearSustainTime(pawn)) {
                    distressTimer = -1;
                }
            }

            if (scriptedpawn::bHasCloak(pawn)) {
                static const Name nameEnableCloak("EnableCloak");
                vm::Call call(pawn, nameEnableCloak);
                if (call.valid()) {
                    call.b(pawn::Health(pawn) <= scriptedpawn::CloakThreshold(pawn)).run();
                }
            }
            if (pawn::bAdvancedTactics(pawn) && (actor::Acceleration(pawn).zero() || actor::Physics(pawn) != PHYS_Walking || scriptedpawn::TurnDirection(pawn) == 0)) {
                pawn::bAdvancedTactics(pawn) = 0;
                if (scriptedpawn::TurnDirection(pawn) != 0) {
                    pawn::MoveTimer(pawn) -= 4.0f;
                }
                scriptedpawn::ActorAvoiding(pawn) = nullptr;
                scriptedpawn::NextDirection(pawn) = 0;
                scriptedpawn::TurnDirection(pawn) = 0;
                scriptedpawn::bClearedObstacle(pawn) = 1;
                scriptedpawn::ObstacleTimer(pawn) = 0;
            }
            if (pawn::bOnFire(pawn)) {
                pawn::burnTimer(pawn) += deltaSeconds;
                if (pawn::burnTimer(pawn) >= scriptedpawn::BurnPeriod(pawn)) {
                    static const Name nameExtinguishFire("ExtinguishFire");
                    vm::Call(pawn, nameExtinguishFire).run();
                }
            }
            if (pawn->destroyed) {
                return false;
            }
            if (lowPriority && scriptedpawn::BleedRate(pawn) > 0 && scriptedpawn::bCanBleed(pawn)) {
                float speed = std::clamp(actor::Velocity(pawn).size() / 512.0f, 0.05f, 1.0f);
                float period = ((1.0f - std::clamp(scriptedpawn::BleedRate(pawn), 0.0f, 1.0f)) + 0.1f) / speed;
                float& dropCounter = scriptedpawn::DropCounter(pawn);
                dropCounter += deltaSeconds;
                static const Name nameSpurtBlood("SpurtBlood");
                while (dropCounter >= period && !pawn->destroyed) {
                    vm::Call(pawn, nameSpurtBlood).run();
                    dropCounter -= period;
                }
                scriptedpawn::BleedRate(pawn) -= deltaSeconds / scriptedpawn::ClotPeriod(pawn);
                if (scriptedpawn::BleedRate(pawn) <= 0) {
                    dropCounter = 0;
                    scriptedpawn::BleedRate(pawn) = 0;
                }
            }
            return !pawn->destroyed;
        }

        namespace {
            bool pendingConTextReload = false;

            std::string mapLocalizationPackage(const World& world)
            {
                if (!world.level) {
                    return {};
                }
                std::string pkg = world.level->outermost()->name.str();
                if (size_t dot = pkg.rfind('.'); dot != std::string::npos) {
                    pkg.resize(dot);
                }
                return pkg;
            }

            void applyWorldMapLocalization(World& world)
            {
                std::string mapPkg = mapLocalizationPackage(world);
                if (mapPkg.empty()) {
                    return;
                }
                for (UObject* a : world.actors) {
                    if (a && !a->destroyed) {
                        config::applyObjectLocalization(a, mapPkg);
                    }
                }
            }

            std::string missionTextPackage(DeusExState& s)
            {
                std::string conversations = s.levelInfo ? deusexlevelinfo::ConversationPackage(s.levelInfo) : std::string();
                return conversations.empty() || iequals(conversations, "DeusExConversations") ? "DeusExConText" : conversations + "Text";
            }

            bool isConversationActive(const World& world)
            {
                if (UObject* player = world.player()) {
                    UClass* dxPlayer = objects::findClass("DeusEx.DeusExPlayer");
                    if (dxPlayer && player->isA(dxPlayer)) {
                        if (deusexplayer::ConPlay(player) || deusexplayer::DataLinkPlay(player)) {
                            return true;
                        }
                    }
                }
                UClass* conPlayClass = objects::findClass("DeusEx.ConPlay");
                UClass* dataLinkClass = objects::findClass("DeusEx.DataLinkPlay");
                for (UObject* a : world.actors) {
                    if (!a || a->destroyed) {
                        continue;
                    }
                    if ((conPlayClass && a->isA(conPlayClass)) || (dataLinkClass && a->isA(dataLinkClass))) {
                        return true;
                    }
                }
                return false;
            }

            void loadMissionConversations(World& world, bool reloadPackage)
            {
                DeusExState& s = state();
                std::string textPackage = missionTextPackage(s);
                std::unordered_map<Name, float> playedTimes;
                std::vector<UObject*> boundActors;

                if (reloadPackage) {
                    pendingConTextReload = false;
                    for (UObject* item = s.mission ? objectField(s.mission, "conversations") : nullptr; item; item = objectField(item, "Next")) {
                        UObject* con = objectField(item, "ConObject");
                        if (con && !con->destroyed) {
                            float t = conversation::lastPlayedTime(con);
                            if (t != 0.0f) {
                                playedTimes[conversation::conName(con)] = t;
                            }
                        }
                    }
                    for (UObject* a : world.actors) {
                        if (a && !a->destroyed && a->isA(engineClasses().actor) && actor::ConListItems(a)) {
                            actor::ConListItems(a) = nullptr;
                            boundActors.push_back(a);
                        }
                    }
                    s.mission = nullptr;
                    s.missionList = nullptr;
                    std::filesystem::path pkgPath = config::localizedPackagePath(textPackage);
                    if (!pkgPath.empty()) {
                        objects::setPackageFile(Name(textPackage), pkgPath);
                    } else {
                        objects::unloadPackage(Name(textPackage));
                    }
                }

                if (!s.missionList || !iequals(s.missionList->outermost()->name.str(), textPackage)) {
                    if (!reloadPackage) {
                        std::filesystem::path pkgPath = config::localizedPackagePath(textPackage);
                        if (!pkgPath.empty()) {
                            objects::setPackageFile(Name(textPackage), pkgPath);
                        }
                    }
                    objects::loadPackage(Name(textPackage));
                    s.missionList = objects::findObject(textPackage + ".ConMissionList", nullptr);
                    objects::flushLoads();
                }
                if (!s.missionList || !s.levelInfo) {
                    return;
                }
                int32_t missionNumber = deusexlevelinfo::missionNumber(s.levelInfo);
                for (UObject* item = objectField(s.missionList, "missions"); item; item = objectField(item, "Next")) {
                    UObject* mission = objectField(item, "ConObject");
                    if (!mission) {
                        continue;
                    }
                    objects::ensureLoaded(mission);
                    uint8_t* number = field(mission, "missionNumber");
                    if (number && *reinterpret_cast<int32_t*>(number) == missionNumber) {
                        s.mission = mission;
                        break;
                    }
                }
                objects::flushLoads();
                linkConversations();

                if (!playedTimes.empty() && s.mission) {
                    for (UObject* item = objectField(s.mission, "conversations"); item; item = objectField(item, "Next")) {
                        UObject* con = objectField(item, "ConObject");
                        if (con && !con->destroyed) {
                            auto it = playedTimes.find(conversation::conName(con));
                            if (it != playedTimes.end()) {
                                conversation::lastPlayedTime(con) = it->second;
                            }
                        }
                    }
                }
                for (UObject* a : boundActors) {
                    bindConversations(a);
                }
            }
        }

        void applyVanillaFixes()
        {
            std::string section = config::system().get("Engine.Engine", "GameEngine").value_or("DeusEx.DeusExGameEngine");
            vanillaFixes = !iequals(config::system().get(section, "FixVanillaBugs").value_or("True"), "False");
            UClass* scripted = engineClasses().scriptedPawn;
            if (!scripted) {
                return;
            }
            for (const char* stateName : { "Stunned", "RubbingEyes" }) {
                overrideStateFunction(scripted, stateName, "TakeDamage", vanillaFixes ? nativeIncapacitatedTakeDamage : nullptr);
                overrideStateFunction(scripted, stateName, "ReactToInjury", vanillaFixes ? nativeIncapacitatedReactToInjury : nullptr);
            }
        }

        void shatterMirrorsIntoGlass(World& world)
        {
            constexpr uint32_t PF_Mirrored = 0x08000000;
            UClass* moverClass = objects::findClass("DeusEx.DeusExMover");
            UClass* woodClass = objects::findClass("DeusEx.WoodFragment");
            UClass* glassClass = objects::findClass("DeusEx.GlassFragment");
            if (!moverClass || !woodClass || !glassClass) {
                return;
            }
            for (UObject* a : world.actors) {
                if (!a || a->destroyed || !a->isA(moverClass) || !deusexmover::bBreakable(a) || deusexmover::FragmentClass(a) != woodClass) {
                    continue;
                }
                UModel* brush = cast<UModel>(actor::Brush(a));
                if (!brush) {
                    continue;
                }
                objects::ensureLoaded(brush);
                if (!brush->polys) {
                    continue;
                }
                objects::ensureLoaded(brush->polys);
                bool mirrored = std::any_of(brush->polys->polys.begin(), brush->polys->polys.end(), [](const Poly& poly) {
                    return (poly.polyFlags & PF_Mirrored) != 0;
                });
                if (!mirrored) {
                    continue;
                }
                deusexmover::FragmentClass(a) = glassClass;
                deusexmover::ExplodeSound1(a) = objects::loadObject("DeusExSounds.Generic.GlassBreakLarge", nullptr);
                deusexmover::ExplodeSound2(a) = objects::loadObject("DeusExSounds.Generic.GlassBreakSmall", nullptr);
            }
        }

        void levelLoaded(World& world)
        {
            applyVanillaFixes();
            shatterMirrorsIntoGlass(world);
            alignCrosshair();
            scaleScopeView();
            DeusExState& s = state();
            s.levelInfo = nullptr;
            s.mission = nullptr;
            pendingConTextReload = false;
            config::clearObjectLocalizationSnapshots();
            UClass* levelInfoClass = objects::findClass("DeusEx.DeusExLevelInfo");
            for (UObject* a : world.actors) {
                if (a && levelInfoClass && a->isA(levelInfoClass)) {
                    s.levelInfo = a;
                    break;
                }
            }
            applyWorldMapLocalization(world);
            loadMissionConversations(world, false);
        }

        void reloadWorldLocalization(World* world)
        {
            struct ClassPropDiff {
                UClass* cls;
                UProperty* prop;
                int32_t index;
                std::string oldVal;
                std::string newVal;
            };
            std::vector<ClassPropDiff> diffs;
            config::reloadClassLocalization([&](UClass* cls, UProperty* prop, int32_t index, std::string_view oldVal, std::string_view newVal) {
                diffs.push_back({ cls, prop, index, std::string(oldVal), std::string(newVal) });
            });
            if (!world) {
                return;
            }
            if (!diffs.empty()) {
                for (UObject* a : world->actors) {
                    if (!a || a->destroyed || !a->cls || !a->data) {
                        continue;
                    }
                    for (const ClassPropDiff& d : diffs) {
                        if (!a->isA(d.cls) || d.index < 0 || d.index >= d.prop->arrayDim) {
                            continue;
                        }
                        uint8_t* addr = a->data + d.prop->offset + static_cast<size_t>(d.index) * d.prop->elementSize();
                        if (d.prop->type == PropType::Str || d.prop->type == PropType::String) {
                            std::string& cur = *reinterpret_cast<std::string*>(addr);
                            if (cur == d.oldVal) {
                                cur = d.newVal;
                            }
                        } else if (d.prop->toText(addr) == d.oldVal) {
                            d.prop->fromText(addr, d.newVal);
                        }
                    }
                }
            }
            applyWorldMapLocalization(*world);
            if (!state().levelInfo) {
                return;
            }
            if (isConversationActive(*world)) {
                pendingConTextReload = true;
            } else {
                loadMissionConversations(*world, true);
            }
        }

        void flushPendingLocalization(World* world)
        {
            if (!pendingConTextReload || !world || !state().levelInfo) {
                return;
            }
            if (!isConversationActive(*world)) {
                loadMissionConversations(*world, true);
            }
        }
    }

    namespace engine {
        namespace {
            void nativeDeusExPlayerViewFlash(UObject* self, Frame& stack, void*)
            {
                const float deltaTime = vm::get<float>(stack);
                vm::finish(stack);
                if (!self || !self->data) {
                    return;
                }
                float reductionFactor = 2.0f;
                if (offsets_deusexplayer.FlashTimer != 0) {
                    float& flashTimer = deusexplayer::FlashTimer(self);
                    if (flashTimer > 0.0f) {
                        if (flashTimer < deltaTime) {
                            flashTimer = 0.0f;
                        } else {
                            reductionFactor = 0.0f;
                            flashTimer -= deltaTime;
                        }
                    }
                }
                if (playerpawn::bNoFlash(self) != 0) {
                    playerpawn::InstantFlash(self) = 0.0f;
                    playerpawn::InstantFog(self) = {};
                }
                const float delta = std::min(0.1f, std::max(0.0f, deltaTime));
                UObject* headZone = reinterpret_cast<const PointRegion*>(pawn::HeadRegion(self))->zone;
                Vector zoneFlash {};
                Vector zoneFog {};
                if (headZone && !headZone->destroyed && headZone->data && headZone->hasClassBit(CLS_ZoneInfo)) {
                    zoneFlash = zoneinfo::ViewFlash(headZone);
                    zoneFog = zoneinfo::ViewFog(headZone);
                }
                float& desiredFlashScale = playerpawn::DesiredFlashScale(self);
                Vector& desiredFlashFog = playerpawn::DesiredFlashFog(self);
                float& instantFlash = playerpawn::InstantFlash(self);
                Vector& instantFog = playerpawn::InstantFog(self);
                Vector& flashScale = playerpawn::FlashScale(self);
                Vector& flashFog = playerpawn::FlashFog(self);
                const float goalScale = 1.0f + desiredFlashScale + playerpawn::ConstantGlowScale(self) + zoneFlash.x;
                const Vector goalFog = desiredFlashFog + playerpawn::ConstantGlowFog(self) + zoneFog;
                desiredFlashScale -= desiredFlashScale * reductionFactor * delta;
                desiredFlashFog -= desiredFlashFog * (reductionFactor * delta);
                flashScale.x += (goalScale - flashScale.x + instantFlash) * 10.0f * delta;
                flashFog += (goalFog - flashFog + instantFog) * (10.0f * delta);
                instantFlash = 0.0f;
                instantFog = {};

                if (flashScale.x > 0.981f && goalScale > 0.981f) {
                    flashScale.x = 1.0f;
                }
                flashScale = Vector { flashScale.x, flashScale.x, flashScale.x };

                if (flashFog.x < 0.019f && goalFog.x <= 0.001f) {
                    flashFog.x = 0.0f;
                }
                if (flashFog.y < 0.019f && goalFog.y <= 0.001f) {
                    flashFog.y = 0.0f;
                }
                if (flashFog.z < 0.019f && goalFog.z <= 0.001f) {
                    flashFog.z = 0.0f;
                }
            }
        }

        void nativePatrollingPickStartPoint(UObject* self, Frame& stack, void* result)
        {
            vm::finish(stack);
            if (!World::current || !World::current->levelInfo) {
                vm::ret<UObject*>(result, nullptr);
                return;
            }
            UObject* navList = levelinfo::NavigationPointList(World::current->levelInfo);
            for (UObject* nav = navList; nav; nav = navigationpoint::nextNavigationPoint(nav)) {
                navigationpoint::visitedWeight(nav) = 0;
            }

            static UClass* patrolClass = nullptr;
            static size_t nextPatrolOffset = 0;
            static bool patrolResolved = false;
            if (!patrolResolved) {
                patrolClass = objects::findClass("Engine.PatrolPoint");
                if (patrolClass) {
                    static const Name nameNextPatrolPoint("NextPatrolPoint");
                    if (UProperty* prop = patrolClass->findProperty(nameNextPatrolPoint)) {
                        nextPatrolOffset = prop->offset;
                    }
                }
                patrolResolved = true;
            }

            UObject* closestNav = nullptr;
            float closestDistSq = 100000.0f * 100000.0f;
            if (patrolClass && nextPatrolOffset != 0) {
                const Name orderTag = scriptedpawn::OrderTag(self);
                const Vector selfLoc = actor::Location(self);
                for (UObject* nav = navList; nav; nav = navigationpoint::nextNavigationPoint(nav)) {
                    if (nav->isA(patrolClass) && actor::Tag(nav) == orderTag) {
                        UObject* curNav = nav;
                        while (curNav && curNav->isA(patrolClass)) {
                            if (navigationpoint::visitedWeight(curNav) != 0) {
                                break;
                            }
                            const Vector diff = selfLoc - actor::Location(curNav);
                            const float curDistSq = diff.x * diff.x + diff.y * diff.y + diff.z * diff.z;
                            if (!closestNav || curDistSq < closestDistSq) {
                                closestNav = curNav;
                                closestDistSq = curDistSq;
                            }
                            navigationpoint::visitedWeight(curNav) = 1;
                            curNav = *reinterpret_cast<UObject**>(curNav->data + nextPatrolOffset);
                        }
                    }
                }
            }
            vm::ret<UObject*>(result, closestNav);
        }

        void nativeLoudNoiseScore(UObject* self, Frame& stack, void* result)
        {
            UObject* receiver = vm::get<UObject*>(stack);
            (void)receiver;
            UObject* sender = vm::get<UObject*>(stack);
            float score = vm::get<float>(stack);
            vm::finish(stack);

            UObject* pawnSender = (sender && isPawn(sender)) ? sender : (sender ? actor::Instigator(sender) : nullptr);
            if (!pawnSender || !isValidEnemyHelper(self, pawnSender, true)) {
                score = 0.0f;
            }
            vm::ret<float>(result, score);
        }

        void nativeCheckEnemyPresence(UObject* self, Frame& stack, void* result)
        {
            float deltaSeconds = vm::get<float>(stack);
            bool bCheckPlayer = vm::getBool(stack);
            bool bCheckOther = vm::getBool(stack);
            vm::finish(stack);

            bool bValid = false;
            bool bCanSee = false;

            if (scriptedpawn::bReactPresence(self) && scriptedpawn::bLookingForEnemy(self) && !scriptedpawn::bNoNegativeAlliances(self)) {
                bool bCheck = !scriptedpawn::PotentialEnemyAlliance(self).none();
                if (!bCheck) {
                    const AllianceExLayout& layout = allianceExLayout(self);
                    if (layout.valid) {
                        const int32_t limit = std::min<int32_t>(16, layout.arrayDim);
                        for (int32_t i = 0; i < limit; i++) {
                            const uint8_t* entry = self->data + layout.offset + static_cast<size_t>(i) * layout.elemSize;
                            const float level = *reinterpret_cast<const float*>(entry + layout.levelOffset);
                            const float agitation = *reinterpret_cast<const float*>(entry + layout.agitationOffset);
                            if (level < 0.0f || agitation >= 1.0f) {
                                bCheck = true;
                                break;
                            }
                        }
                    }
                }

                if (bCheck) {
                    bValid = true;
                    scriptedpawn::CyclePeriod(self) += deltaSeconds;
                    int32_t count = 0;
                    int32_t checked = 0;
                    const int32_t lastCycle = scriptedpawn::cycleIndex(self);
                    UClass* pawnClass = engineClasses().pawn;
                    if (World::current && pawnClass) {
                        const size_t total = World::current->actors.size();
                        size_t slot = (lastCycle >= 0 && static_cast<size_t>(lastCycle) < total) ? static_cast<size_t>(lastCycle) : 0;
                        size_t limit = total;
                        size_t scanned = 0;
                        while (true) {
                            UObject* candidate = nullptr;
                            if (World::useCyclePawnIndex) {
                                candidate = World::current->nextCycledActor(pawnClass, slot, limit, scanned);
                                scriptedpawn::cycleIndex(self) = static_cast<int32_t>(slot);
                            } else {
                                while (scanned < limit) {
                                    if (slot >= World::current->actors.size()) {
                                        slot = 0;
                                    }
                                    UObject* a = World::current->actors[slot++];
                                    scanned++;
                                    if (a && !a->destroyed && a->isA(pawnClass)) {
                                        candidate = a;
                                        break;
                                    }
                                }
                                scriptedpawn::cycleIndex(self) = static_cast<int32_t>(slot);
                            }
                            if (!candidate) {
                                break;
                            }

                            bool bValidEnemy = isValidEnemyHelper(self, candidate, true);
                            bool bPotentialEnemy = false;
                            if (!bValidEnemy && scriptedpawn::PotentialEnemyTimer(self) > 0.0f) {
                                if (scriptedpawn::PotentialEnemyAlliance(self) == pawn::Alliance(candidate)) {
                                    bPotentialEnemy = true;
                                }
                            }
                            if (bValidEnemy || bPotentialEnemy) {
                                count++;
                                const bool bPlayer = candidate->hasClassBit(CLS_PlayerPawn);
                                if ((bPlayer && bCheckPlayer) || (!bPlayer && bCheckOther)) {
                                    static const Name nameComputeVis("ComputeActorVisibility");
                                    vm::Call visCall(self, nameComputeVis);
                                    float actorVis = 0.0f;
                                    if (visCall.valid()) {
                                        visCall.obj(candidate).run();
                                        if (visCall.returnValue()) {
                                            actorVis = *reinterpret_cast<float*>(visCall.returnValue());
                                        }
                                    }
                                    static const Name nameAICanSee("AICanSee");
                                    vm::Call seeCall(self, nameAICanSee);
                                    float visibility = 0.0f;
                                    if (seeCall.valid()) {
                                        seeCall.obj(candidate).f(actorVis).b(true).b(true).b(true).b(true).run();
                                        if (seeCall.returnValue()) {
                                            visibility = *reinterpret_cast<float*>(seeCall.returnValue());
                                        }
                                    }
                                    if (visibility > 0.0f) {
                                        if (bPotentialEnemy) {
                                            static const Name nameIncAgit("IncreaseAgitation");
                                            vm::Call agitCall(self, nameIncAgit);
                                            if (agitCall.valid()) {
                                                agitCall.obj(candidate).f(1.0f).run();
                                            }
                                            scriptedpawn::PotentialEnemyAlliance(self) = Name();
                                            scriptedpawn::PotentialEnemyTimer(self) = 0.0f;
                                            bValidEnemy = isValidEnemyHelper(self, candidate, true);
                                        }
                                        if (bValidEnemy) {
                                            visibility += pawn::VisibilityThreshold(self);
                                            const Vector diff = actor::Location(self) - actor::Location(candidate);
                                            const float candidateDist = std::sqrt(diff.x * diff.x + diff.y * diff.y + diff.z * diff.z);
                                            if (!scriptedpawn::CycleCandidate(self) || scriptedpawn::CycleDistance(self) > candidateDist) {
                                                scriptedpawn::CycleCandidate(self) = candidate;
                                                scriptedpawn::CycleDistance(self) = candidateDist;
                                            }
                                            if (!bPlayer) {
                                                scriptedpawn::CycleCumulative(self) += 100000.0f;
                                            } else {
                                                scriptedpawn::CycleCumulative(self) += visibility;
                                            }
                                        }
                                    }
                                }
                                if (count >= 1) {
                                    break;
                                }
                            }
                            checked++;
                            if (checked > 20) {
                                break;
                            }
                        }
                    }

                    if (lastCycle >= scriptedpawn::cycleIndex(self)) {
                        static const Name nameCheckCycle("CheckCycle");
                        vm::Call cycleCall(self, nameCheckCycle);
                        UObject* cycleEnemy = nullptr;
                        if (cycleCall.valid()) {
                            cycleCall.run();
                            if (cycleCall.returnValue()) {
                                cycleEnemy = *reinterpret_cast<UObject**>(cycleCall.returnValue());
                            }
                        }
                        if (cycleEnemy) {
                            static const Name nameSetDistressTimer("SetDistressTimer");
                            vm::Call distressCall(self, nameSetDistressTimer);
                            if (distressCall.valid()) {
                                distressCall.run();
                            }
                            static const Name nameSetEnemy("SetEnemy");
                            vm::Call enemyCall(self, nameSetEnemy);
                            if (enemyCall.valid()) {
                                enemyCall.obj(cycleEnemy).f(0.0f).b(true).run();
                            }
                            bCanSee = true;
                        }
                    }
                } else {
                    scriptedpawn::bNoNegativeAlliances(self) = 1;
                }
            }

            static const Name nameSeeking("Seeking");
            const bool surprised = (scriptedpawn::EnemyReadiness(self) > 0.0f) || (vm::stateName(self) == nameSeeking) || (scriptedpawn::bDistressed(self) != 0);
            static const Name nameUpdateReaction("UpdateReactionLevel");
            vm::Call reactionCall(self, nameUpdateReaction);
            if (reactionCall.valid()) {
                reactionCall.b(surprised).f(deltaSeconds).run();
            }

            if (!bValid) {
                scriptedpawn::CycleCumulative(self) = 0.0f;
                scriptedpawn::CyclePeriod(self) = 0.0f;
                scriptedpawn::CycleCandidate(self) = nullptr;
                scriptedpawn::CycleDistance(self) = 0.0f;
                scriptedpawn::CycleTimer(self) = 0.0f;
            }

            vm::retBool(result, bCanSee);
        }

        void nativeDeusExDecorationTick(UObject* self, Frame& stack, void*)
        {
            float deltaTime = vm::get<float>(stack);
            (void)deltaTime;
            vm::finish(stack);
            if (!World::current || !World::current->levelInfo) {
                return;
            }
            UObject* levelInfo = World::current->levelInfo;

            if (deusexdecoration::bFloating(self)) {
                const float ang = 2.0f * 3.14159265f * levelinfo::TimeSeconds(levelInfo) / 4.0f;
                Rotator rot = deusexdecoration::origRot(self);
                rot.pitch += static_cast<int32_t>(std::sin(ang) * 512.0f);
                rot.roll += static_cast<int32_t>(std::cos(ang) * 512.0f);
                rot.yaw += static_cast<int32_t>(std::sin(ang) * 256.0f);
                CheckResult hit;
                World::current->moveActor(self, {}, rot, hit, false, false, false, false);
            }

            if (UObject* fly = deusexdecoration::flyGen(self)) {
                const Vector loc = actor::Location(self);
                const Rotator rot = actor::Rotation(self);
                const Vector flyLoc = actor::Location(fly);
                const Rotator flyRot = actor::Rotation(fly);
                if (flyLoc.x != loc.x || flyLoc.y != loc.y || flyLoc.z != loc.z
                    || flyRot.pitch != rot.pitch || flyRot.yaw != rot.yaw || flyRot.roll != rot.roll) {
                    World::current->farMoveActor(fly, loc, false, false);
                    CheckResult hit;
                    World::current->moveActor(fly, {}, rot, hit, false, false, false, false);
                }
            }

            if (actor::ConListItems(self)) {
                if (UObject* player = World::current->player()) {
                    static const Name nameStartConversation("StartConversation");
                    vm::Call convCall(player, nameStartConversation);
                    if (convCall.valid()) {
                        convCall.obj(self).byte(3).run();
                    }
                }
            }

            if (levelinfo::NetMode(levelInfo) != 0) {
                const Vector vel = actor::Velocity(self);
                const float velSq = vel.x * vel.x + vel.y * vel.y + vel.z * vel.z;
                if (velSq > 0.0f && velSq < 25.0f) {
                    actor::Velocity(self) = {};
                }
            }
        }

        void nativeDeusExMoverTick(UObject* self, Frame& stack, void*)
        {
            float deltaTime = vm::get<float>(stack);
            vm::finish(stack);
            deusexmover::TimeSinceReset(self) += deltaTime;
            if (World::current && World::current->levelInfo && levelinfo::NetMode(World::current->levelInfo) != 0) {
                if (!deusexmover::bPicking(self) && deusexmover::lockStrength(self) == 0.0f && !deusexmover::bLocked(self)) {
                    if (deusexmover::TimeSinceReset(self) > deusexmover::TimeToReset(self)) {
                        deusexmover::lockStrength(self) = deusexmover::initiallockStrength(self);
                        deusexmover::TimeSinceReset(self) = 0.0f;
                        if (deusexmover::lockStrength(self) > 0.0f) {
                            static const Name nameDoClose("DoClose");
                            vm::Call closeCall(self, nameDoClose);
                            if (closeCall.valid()) {
                                closeCall.run();
                            }
                            deusexmover::bLocked(self) = deusexmover::bInitialLocked(self);
                        }
                    }
                }
                if (deusexmover::bLocked(self) && mover::KeyNum(self) != 0) {
                    static const Name nameDoClose("DoClose");
                    vm::Call closeCall(self, nameDoClose);
                    if (closeCall.valid()) {
                        closeCall.run();
                    }
                }
            }
        }

        void nativeShadowTick(UObject* self, Frame& stack, void*)
        {
            float deltaTime = vm::get<float>(stack);
            (void)deltaTime;
            vm::finish(stack);
            if (!World::current || !self || !self->data) {
                return;
            }
            UObject* owner = actor::Owner(self);
            if (!owner || owner->destroyed) {
                World::current->destroy(self);
                return;
            }

            static size_t lastLocOff = 0;
            static size_t bHasDecalOff = 0;
            static UClass* shadowCls = nullptr;
            if (shadowCls != self->cls) {
                shadowCls = self->cls;
                static const Name nameLastLocation("lastLocation");
                static const Name nameBHasDecal("bHasDecal");
                if (UProperty* p = shadowCls->findProperty(nameLastLocation)) {
                    lastLocOff = p->offset;
                }
                if (UProperty* p = shadowCls->findProperty(nameBHasDecal)) {
                    bHasDecalOff = p->offset;
                }
            }
            if (lastLocOff == 0 || bHasDecalOff == 0 || !owner->data) {
                return;
            }

            Vector& lastLoc = *reinterpret_cast<Vector*>(self->data + lastLocOff);
            uint32_t& bHasDecal = *reinterpret_cast<uint32_t*>(self->data + bHasDecalOff);
            const Vector ownerLoc = actor::Location(owner);
            const Vector dLoc = ownerLoc - lastLoc;
            if ((World::current->inStasis(owner) || (dLoc.x * dLoc.x + dLoc.y * dLoc.y + dLoc.z * dLoc.z) < 0.01f) && bHasDecal) {
                return;
            }

            const bool recentlyDrewShadow = std::max(World::current->timeSeconds - actor::LastRenderTime(self), 0.0f) < 1.0f;
            const bool recentlyDrewOwner = std::max(World::current->timeSeconds - actor::LastRenderTime(owner), 0.0f) < 1.0f;
            bool doDraw = recentlyDrewShadow || recentlyDrewOwner;

            if (bHasDecal) {
                detachDecal(*World::current, self);
                bHasDecal = 0;
            }

            if (engineClasses().deusExPlayer && owner->isA(engineClasses().deusExPlayer)) {
                doDraw = true;
            }
            if (!doDraw) {
                return;
            }

            lastLoc = ownerLoc;
            const Vector endTrace { ownerLoc.x, ownerLoc.y, ownerLoc.z - 480.0f };
            CheckResult hit;
            if (World::current->lineCheck(hit, ownerLoc, endTrace, {}, self, TRACE_AllColliding | TRACE_OnlyProjActor) && hit.actor) {
                const Vector diff = hit.location - ownerLoc;
                const float dist = std::sqrt(diff.x * diff.x + diff.y * diff.y + diff.z * diff.z);
                float drawScale = (actor::CollisionRadius(owner) / 15.0f) - ((dist - actor::CollisionHeight(owner)) / 130.0f);
                if (engineClasses().scriptedPawn && owner->isA(engineClasses().scriptedPawn)) {
                    drawScale *= scriptedpawn::ShadowScale(owner);
                }
                if (drawScale < 0.0f) {
                    drawScale = 0.0f;
                }
                actor::DrawScale(self) = drawScale;
                World::current->farMoveActor(self, hit.location, false, false);
                CheckResult rotHit;
                World::current->moveActor(self, {}, vectorRotation(hit.normal), rotHit, false, false, false, false);
                attachDecal(*World::current, self, 32.0f, Vector { 0.1f, 0.1f, 0.0f });
                bHasDecal = 1;
            }
        }

        UObject* instigatorToPawnHelper(UObject* self, UObject* eventActor)
        {
            static UClass* decoClass = nullptr;
            static UClass* projClass = nullptr;
            static bool classesResolved = false;
            if (!classesResolved) {
                decoClass = objects::findClass("DeusEx.DeusExDecoration");
                projClass = objects::findClass("DeusEx.DeusExProjectile");
                classesResolved = true;
            }

            if (eventActor) {
                if (engineClasses().inventory && eventActor->isA(engineClasses().inventory)) {
                    if (UObject* owner = actor::Owner(eventActor)) {
                        eventActor = owner;
                    }
                } else if (decoClass && eventActor->isA(decoClass)) {
                    eventActor = World::current ? World::current->player() : nullptr;
                } else if (projClass && eventActor->isA(projClass)) {
                    eventActor = actor::Instigator(eventActor);
                }
            }

            if (eventActor && isPawn(eventActor) && eventActor != self) {
                return eventActor;
            }
            return nullptr;
        }

        void nativeInstigatorToPawn(UObject* self, Frame& stack, void* result)
        {
            UObject* eventActor = vm::get<UObject*>(stack);
            vm::finish(stack);
            vm::ret<UObject*>(result, instigatorToPawnHelper(self, eventActor));
        }

        void nativeDistressScore(UObject* self, Frame& stack, void* result)
        {
            UObject* receiver = vm::get<UObject*>(stack);
            (void)receiver;
            UObject* sender = vm::get<UObject*>(stack);
            float score = vm::get<float>(stack);
            vm::finish(stack);

            UObject* pawnSender = instigatorToPawnHelper(self, sender);
            if (!pawnSender) {
                score = 0.0f;
            } else if (pawnAllianceType(self, pawnSender) != 0 && !scriptedpawn::bFearDistress(self)) {
                score = 0.0f;
            } else if (engineClasses().scriptedPawn && pawnSender->isA(engineClasses().scriptedPawn) && !scriptedpawn::bDistressed(pawnSender)) {
                score = 0.0f;
            }
            vm::ret<float>(result, score);
        }

        void nativeDeusExFragmentTick(UObject* self, Frame& stack, void*)
        {
            float deltaTime = vm::get<float>(stack);
            (void)deltaTime;
            vm::finish(stack);

            if (World::current && World::current->levelInfo && levelinfo::NetMode(World::current->levelInfo) != 0 && actor::Role(self) == 4) {
                return;
            }

            static UClass* fragCls = nullptr;
            static size_t bSmokingOff = 0;
            static size_t smokeGenOff = 0;
            if (fragCls != self->cls && self->cls) {
                fragCls = self->cls;
                if (UProperty* p = fragCls->findProperty(Name("bSmoking"))) {
                    bSmokingOff = p->offset;
                }
                if (UProperty* p = fragCls->findProperty(Name("smokeGen"))) {
                    smokeGenOff = p->offset;
                }
            }
            if (bSmokingOff && smokeGenOff && self->data) {
                const bool smoking = (*reinterpret_cast<const uint32_t*>(self->data + bSmokingOff)) != 0;
                UObject* smokeGen = *reinterpret_cast<UObject**>(self->data + smokeGenOff);
                static const Name nameDying("Dying");
                if (smoking && vm::stateName(self) != nameDying && !smokeGen) {
                    static const Name nameAddSmoke("AddSmoke");
                    vm::Call addSmokeCall(self, nameAddSmoke);
                    if (addSmokeCall.valid()) {
                        addSmokeCall.run();
                    }
                }
            }

            const float lifeSpan = actor::LifeSpan(self);
            if (lifeSpan <= 2.0f) {
                if (actor::Style(self) != 3) {
                    actor::Style(self) = 3;
                }
                actor::ScaleGlow(self) = lifeSpan * 0.5f;
            }
        }

        void nativeBloodDropTick(UObject* self, Frame& stack, void*)
        {
            float deltaTime = vm::get<float>(stack);
            (void)deltaTime;
            vm::finish(stack);

            if (!World::current || !self || !self->data) {
                return;
            }
            const Vector vel = actor::Velocity(self);
            if (vel.x == 0.0f && vel.y == 0.0f && vel.z == 0.0f) {
                static UClass* bloodSplatClass = nullptr;
                if (!bloodSplatClass) {
                    bloodSplatClass = objects::findClass("DeusEx.BloodSplat");
                }
                if (bloodSplatClass) {
                    World::current->spawn(bloodSplatClass, self, Name(), actor::Location(self), Rotator { 16384, 0, 0 }, nullptr, false);
                }
                World::current->destroy(self);
            } else {
                CheckResult hit;
                World::current->moveActor(self, {}, vectorRotation(vel), hit, false, false, false, false);
            }
        }

        void registerDeusExNatives()
        {
            vm::registerNative(2100, nativeConBindEvents);
            vm::registerNative(2101, nativeConBindEvents);
            vm::registerNative(2102, nativeConBindEvents);
            vm::registerNative(2106, nativeGetAllianceType);
            vm::registerNative(2107, nativeGetPawnAllianceType);
            vm::registerNative(2105, nativeIsValidEnemy);
            vm::registerNative(2109, nativeAddCarcass);
            vm::registerNative(2108, nativeHaveSeenCarcass);
            vm::registerNative(3015, nativeCreateDumpLocation);
            vm::registerNative(3014, nativeCreateDataVaultImageNote);
            vm::registerNative(3013, nativeCreateGameDirectory);
            vm::registerNative(3010, nativeCreateLog);
            vm::registerNative(3003, nativeCreateHistoryEvent);
            vm::registerNative(3002, nativeCreateHistory);
            vm::registerNative(3001, nativeSetBoolFlagFromString);
            vm::registerNative(1099, nativeGetDeusExVersion);
            vm::registerNative(3011, nativeSaveGame);
            vm::registerNative(3012, nativeDeleteSaveGameFiles);
            vm::registerNative(3016, nativeUnloadTexture);
            vm::registerNative(3075, nativeUpdateTimeStamp);
            vm::registerNative(3017, nativeUpdateParticles);
            for (int32_t index = 3020; index <= 3040; index++) {
                vm::registerNative(index, nativeNothing);
            }
            vm::registerNative(3020, nativeEmptyString);
            vm::registerNative(3021, nativeEmptyString);
            vm::registerNative(3022, nativeZeroInt);
            vm::registerNative(3023, nativeZeroInt);
            vm::registerNative(3024, nativeFalse);
            vm::registerNative(3027, nativeFalse);
            vm::registerNative(3028, nativeFalse);
            vm::registerNative(3029, nativeZeroInt);
            vm::registerNative(3030, nativeFalse);
            vm::registerNative(3034, nativeZeroInt);
            vm::registerNative(3035, nativeEmptyString);
            vm::registerNative(3039, nativeFalse);
            vm::registerNative(3040, nativeZeroInt);
            vm::registerNative(3080, nativeGetGameDirectory);
            vm::registerNative(3081, nativeGetNewSaveFileIndex);
            vm::registerNative(3082, nativeGenerateSaveFilename);
            vm::registerNative(3083, nativeGenerateNewSaveFilename);
            vm::registerNative(3084, nativeGetDirCount);
            vm::registerNative(3085, nativeGetDirFilename);
            vm::registerNative(3086, nativeSetDirType);
            vm::registerNative(3087, nativeSetDirFilter);
            vm::registerNative(3088, nativeGetSaveInfo);
            vm::registerNative(3089, nativeGetSaveInfoFromDirectoryIndex);
            vm::registerNative(3090, nativeGetTempSaveInfo);
            vm::registerNative(3091, nativeNothing);
            vm::registerNative(3092, nativeNothing);
            vm::registerNative(3093, nativeGetSaveFreeSpace);
            vm::registerNative(3094, nativeGetSaveDirectorySize);
            vm::registerScriptOverride("DeusExPlayer", "ViewFlash", nativeDeusExPlayerViewFlash, 567, 0xdd8659ea89b9e19aULL);
            vm::registerScriptOverride("ScriptedPawn.Patrolling", "PickStartPoint", nativePatrollingPickStartPoint, 355, 0xb45989be0204541aULL);
            vm::registerScriptOverride("ScriptedPawn", "LoudNoiseScore", nativeLoudNoiseScore, 104, 0xb0c31d0b51d9b4ecULL);
            vm::registerScriptOverride("ScriptedPawn", "CheckEnemyPresence", nativeCheckEnemyPresence, 897, 0x05f8f2c3416211b8ULL);
            vm::registerScriptOverride("DeusExDecoration", "Tick", nativeDeusExDecorationTick, 380, 0x82ddef2e84061961ULL);
            vm::registerScriptOverride("DeusExMover", "Tick", nativeDeusExMoverTick, 219, 0x37f52c05d193e9bbULL);
            vm::registerScriptOverride("Shadow", "Tick", nativeShadowTick, 532, 0x5efdaa05af2f576aULL);
            vm::registerOptionalScriptOverride("ScriptedPawn", "InstigatorToPawn", nativeInstigatorToPawn, 175, 0xefdceb32e5404fa7ULL);
            vm::registerOptionalScriptOverride("ScriptedPawn", "DistressScore", nativeDistressScore, 170, 0x0528430a0ab2da8dULL);
            vm::registerOptionalScriptOverride("DeusExFragment", "Tick", nativeDeusExFragmentTick, 139, 0x032460bf404f721cULL);
            vm::registerOptionalScriptOverride("BloodDrop", "Tick", nativeBloodDropTick, 68, 0x94f1de2a667fe431ULL);
        }
    }
}
