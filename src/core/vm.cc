#include "core/vm.h"

#include "core/objects.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>
#include <stdexcept>
#include <unordered_map>
#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace dx {
    namespace {
        struct ScriptOverrideEntry {
            NativeFunction fn = nullptr;
            size_t expectedSize = 0;
            uint64_t expectedHash = 0;
        };

        struct NativeMaps {
            std::unordered_map<std::string, NativeFunction> byName;
            std::unordered_map<std::string, ScriptOverrideEntry> scriptOverrides;
            std::unordered_map<std::string, ScriptOverrideEntry> optionalScriptOverrides;
            std::vector<std::pair<UFunction*, NativeFunction>> linkedOptionalOverrides;
            bool optionalOverridesEnabled = false;
            std::set<std::string> warned;
        };

        NativeFunction gNativeByIndex[4096] = {};
        UFunction* gNativeIndexFuncs[4096] = {};
        UFunction* gCurrentNative = nullptr;
        Frame* gCurrentFrame = nullptr;
        int gCallDepth = 0;
        uint32_t gAssertionFailures = 0;
        int32_t gRunaway = 0;
        const bool gTracing = std::getenv("DX_TRACE") != nullptr;

        struct VmProfEntry {
            uint64_t calls = 0;
            int64_t selfNs = 0;
            int64_t inclNs = 0;
        };
        int gVmProfFramesLeft = 0;
        int gVmProfTotalFrames = 0;
        std::unordered_map<UStruct*, VmProfEntry> gVmProfStats;
        std::vector<int64_t> gVmProfChildNs;

        NativeMaps& nativeMaps()
        {
            static NativeMaps instance;
            return instance;
        }

        const char* probeNames[] = {
            "Spawned",
            "Destroyed",
            "GainedChild",
            "LostChild",
            "Probe4",
            "Probe5",
            "Trigger",
            "UnTrigger",
            "Timer",
            "HitWall",
            "Falling",
            "Landed",
            "ZoneChange",
            "Touch",
            "UnTouch",
            "Bump",
            "BeginState",
            "EndState",
            "BaseChange",
            "Attach",
            "Detach",
            "ActorEntered",
            "ActorLeaving",
            "KillCredit",
            "AnimEnd",
            "EndedRotation",
            "InterpolateEnd",
            "EncroachingOn",
            "EncroachedBy",
            "FootZoneChange",
            "HeadZoneChange",
            "PainTimer",
            "SpeechTimer",
            "MayFall",
            "Probe34",
            "Die",
            "Tick",
            "PlayerTick",
            "Expired",
            "Probe39",
            "SeePlayer",
            "EnemyNotVisible",
            "HearNoise",
            "UpdateEyeHeight",
            "SeeMonster",
            "SeeFriend",
            "SpecialHandling",
            "BotDesireability",
            "Probe48",
            "Probe49",
            "Probe50",
            "Probe51",
            "Probe52",
            "Probe53",
            "Probe54",
            "Probe55",
            "Probe56",
            "Probe57",
            "Probe58",
            "Probe59",
            "Probe60",
            "Probe61",
            "Probe62",
            "All",
        };

        std::string lowerKey(std::string_view text)
        {
            std::string key(text);
            for (char& c : key) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            return key;
        }

        void evaluateDiscard(Frame& stack, UProperty* property)
        {
            if (!property) {
                stack.step(stack.object, nullptr);
                return;
            }
            std::vector<uint8_t> temp(std::max<size_t>(property->elementSize(), 16) + 16);
            uint8_t* memory = temp.data();
            property->construct(memory);
            stack.step(stack.object, memory);
            property->destroy(memory);
        }

        void unimplementedNative(UObject*, Frame& stack, void* result)
        {
            UFunction* function = gCurrentNative;
            if (!function) {
                while (*stack.code != vm::EX_EndFunctionParms) {
                    stack.step(stack.object, nullptr);
                }
                stack.code++;
                return;
            }
            std::string key = function->outer ? function->outer->name.str() + "." + function->name.str() : function->name.str();
            if (nativeMaps().warned.insert(key).second) {
                std::fprintf(stderr, "unimplemented native %s (%d)\n", key.c_str(), function->nativeIndex);
            }
            for (UProperty* param : function->params) {
                if (*stack.code == vm::EX_EndFunctionParms) {
                    break;
                }
                if (*stack.code == vm::EX_Skip) {
                    stack.code++;
                    stack.readWord();
                }
                evaluateDiscard(stack, param);
            }
            vm::finish(stack);
            if (result && function->returnParm) {
                function->returnParm->clear(static_cast<uint8_t*>(result));
            }
            if (function->functionFlags & FUNC_Iterator) {
                uint16_t endOffset = stack.readWord();
                stack.jump(static_cast<uint16_t>(endOffset + 1));
            }
        }

        inline void traceCall(const char* kind, UObject* context, UFunction* function)
        {
            if (!gTracing || !function) {
                return;
            }
            std::fprintf(stderr, "%*s%s %s.%s\n", gCallDepth * 2, "", kind, context ? context->name.c_str() : "None", function->pathName().c_str());
        }

        inline void callNative(Frame& stack, UObject* context, UFunction* function, NativeFunction native, void* result)
        {
            if (gTracing) {
                traceCall("native", context, function);
            }
            if (native == unimplementedNative) {
                gCurrentNative = function;
            }
            native(context, stack, result);
        }

        std::string floatText(float value)
        {
            char buffer[64];
            std::snprintf(buffer, sizeof(buffer), "%f", static_cast<double>(value));
            return buffer;
        }

        bool parseVector(const std::string& text, Vector& out)
        {
            return std::sscanf(text.c_str(), "%f,%f,%f", &out.x, &out.y, &out.z) == 3;
        }
    }

    uint8_t Frame::readByte()
    {
        return *code++;
    }

    uint16_t Frame::readWord()
    {
        uint16_t value;
        std::memcpy(&value, code, 2);
        code += 2;
        return value;
    }

    int32_t Frame::readInt()
    {
        int32_t value;
        std::memcpy(&value, code, 4);
        code += 4;
        return value;
    }

    float Frame::readFloat()
    {
        float value;
        std::memcpy(&value, code, 4);
        code += 4;
        return value;
    }

    UObject* Frame::readObject()
    {
        return objects::fromHandle(static_cast<uint32_t>(readInt()));
    }

    Name Frame::readName()
    {
        return Name::fromIndex(static_cast<uint32_t>(readInt()));
    }

    void Frame::jump(uint16_t offset)
    {
        code = node->script.data() + offset;
    }

    namespace {
        inline void copyStepProperty(UProperty* property, void* result, uint8_t* address, bool copyArray)
        {
            if (!result || result == address) {
                return;
            }
            if (!copyArray) {
                switch (property->type) {
                case PropType::Byte:
                    *static_cast<uint8_t*>(result) = *address;
                    return;
                case PropType::Int:
                case PropType::Bool:
                case PropType::Float:
                case PropType::Name:
                    std::memcpy(result, address, 4);
                    return;
                case PropType::Object:
                case PropType::Class:
                case PropType::Pointer:
                    std::memcpy(result, address, sizeof(void*));
                    return;
                case PropType::Struct:
                    if (property->structType && property->structType->constructed.empty()) {
                        std::memcpy(result, address, property->structType->size);
                        return;
                    }
                    break;
                case PropType::Str:
                case PropType::String:
                case PropType::Array:
                case PropType::Map:
                case PropType::FixedArray:
                    break;
                }
                property->copy(static_cast<uint8_t*>(result), address);
            } else {
                property->copyAll(static_cast<uint8_t*>(result), address);
            }
        }
        struct FastPropEntry {
            UProperty* prop = nullptr;
            uint32_t handle = 0;
            uint16_t offset = 0;
            PropType type = PropType::Byte;
            uint8_t trivialStructSize = 0;
        };

        constexpr size_t FastPropCacheSize = 1024;
        FastPropEntry gPropCache[FastPropCacheSize] = {};

        inline void stepProperty(Frame& frame, uint8_t token, UObject* context, void* result, bool copyArray)
        {
            const uint32_t handle = static_cast<uint32_t>(frame.readInt());
            FastPropEntry& entry = gPropCache[handle & (FastPropCacheSize - 1)];
            UProperty* property;
            uint32_t propOffset;
            PropType propType;
            uint8_t trivialStructSize;
            if (handle != 0 && entry.handle == handle) {
                property = entry.prop;
                propOffset = entry.offset;
                propType = entry.type;
                trivialStructSize = entry.trivialStructSize;
            } else {
                property = cast<UProperty>(objects::fromHandle(handle));
                propOffset = static_cast<uint32_t>(property->offset);
                propType = property->type;
                trivialStructSize = (propType == PropType::Struct && property->structType && property->structType->constructed.empty() && property->structType->size <= 255)
                    ? static_cast<uint8_t>(property->structType->size)
                    : 0;
                if (handle != 0 && propOffset <= 0xFFFFu) {
                    entry = { property, handle, static_cast<uint16_t>(propOffset), propType, trivialStructSize };
                }
            }
            uint8_t* base = frame.locals;
            if (token == 0x01) {
                if (!context->data) {
                    objects::ensureLoaded(context);
                }
                base = context->data;
            } else if (token == 0x02) {
                base = context->cls->defaultObject->data;
            }
            uint8_t* address = base + propOffset;
            frame.propAddr = address;
            frame.prop = property;
            if (!result || result == address) {
                return;
            }
            if (!copyArray) {
                switch (propType) {
                case PropType::Byte:
                    *static_cast<uint8_t*>(result) = *address;
                    return;
                case PropType::Int:
                case PropType::Bool:
                case PropType::Float:
                case PropType::Name:
                    std::memcpy(result, address, 4);
                    return;
                case PropType::Object:
                case PropType::Class:
                case PropType::Pointer:
                    std::memcpy(result, address, sizeof(void*));
                    return;
                case PropType::Struct:
                    if (trivialStructSize == 12) {
                        std::memcpy(result, address, 12);
                        return;
                    }
                    if (trivialStructSize == 4) {
                        std::memcpy(result, address, 4);
                        return;
                    }
                    if (trivialStructSize > 0) {
                        std::memcpy(result, address, trivialStructSize);
                        return;
                    }
                    break;
                case PropType::Str:
                case PropType::String:
                case PropType::Array:
                case PropType::Map:
                case PropType::FixedArray:
                    break;
                }
                property->copy(static_cast<uint8_t*>(result), address);
            } else {
                property->copyAll(static_cast<uint8_t*>(result), address);
            }
        }

        [[gnu::noinline]] void stepSwitch(Frame& frame)
        {
            uint8_t size = frame.readByte();
            bool isString = size == 0;
            uint8_t switchBuffer[256] = {};
            std::string switchString;
            frame.step(frame.object, isString ? static_cast<void*>(&switchString) : switchBuffer);
            size_t compare = std::max<size_t>(size, 8);
            while (true) {
                frame.code++;
                uint16_t next = frame.readWord();
                if (next == 0xffff) {
                    break;
                }
                bool match;
                if (isString) {
                    std::string value;
                    frame.step(frame.object, &value);
                    match = iequals(value, switchString);
                } else {
                    uint8_t valueBuffer[256] = {};
                    frame.step(frame.object, valueBuffer);
                    match = std::memcmp(switchBuffer, valueBuffer, std::min<size_t>(compare, 256)) == 0;
                }
                if (match) {
                    break;
                }
                frame.jump(next);
            }
        }

        [[gnu::noinline]] void stepEatString(Frame& frame)
        {
            std::string value;
            frame.step(frame.object, &value);
        }

        [[gnu::noinline]] void stepAssertFailed(Frame& frame, uint16_t line)
        {
            gAssertionFailures++;
            vm::critical(frame, "Assertion failed, line " + std::to_string(line));
        }

        [[gnu::noinline]] void stepNewObject(Frame& frame, UObject* context, void* result)
        {
            UObject* outerObject = context;
            Name objectName;
            int32_t objectFlags = 0;
            UObject* classObject = nullptr;
            frame.step(frame.object, &outerObject);
            frame.step(frame.object, &objectName);
            frame.step(frame.object, &objectFlags);
            frame.step(frame.object, &classObject);
            UClass* newClass = cast<UClass>(classObject);
            UObject* created = nullptr;
            if (newClass) {
                created = objects::newObject(newClass, outerObject ? outerObject : objects::packageObject(Name("Transient")), objectName, static_cast<uint32_t>(objectFlags) & 0x704005u);
            }
            vm::ret<UObject*>(result, created);
        }

        [[gnu::noinline]] void stepNullClassContext(Frame& frame, void* result)
        {
            vm::warn(frame, "accessed null class context");
            uint16_t skip = frame.readWord();
            frame.readByte();
            frame.code += skip;
            frame.nullContext = result;
            frame.propAddr = nullptr;
        }

        [[gnu::noinline]] void stepAccessedNone(Frame& frame, void* result)
        {
            vm::warn(frame, "accessed None");
            uint16_t skip = frame.readWord();
            frame.readByte();
            frame.code += skip;
            frame.nullContext = result;
            frame.propAddr = nullptr;
        }

        [[gnu::noinline]] void warnArrayBounds(Frame& frame, int32_t index, int32_t dim)
        {
            vm::warn(frame, "array index out of bounds " + std::to_string(index) + "/" + std::to_string(dim));
        }

        [[gnu::noinline]] void warnFuncNotFound(Frame& frame, Name functionName)
        {
            vm::warn(frame, "function not found: " + functionName.str());
        }

        [[gnu::noinline]] void warnMissingEndParms(Frame& frame, UFunction* function)
        {
            vm::warn(frame, "missing end of function parms calling " + function->pathName());
        }

        [[gnu::noinline]] void stepUnicodeConst(Frame& frame, void* result)
        {
            std::string text;
            while (true) {
                uint16_t c = frame.readWord();
                if (c == 0) {
                    break;
                }
                text.push_back(c < 256 ? static_cast<char>(c) : '?');
            }
            if (result) {
                *static_cast<std::string*>(result) = text;
            }
        }

        [[gnu::noinline]] void stepStructCompare(Frame& frame, uint8_t token, void* result)
        {
            UStruct* structType = cast<UStruct>(frame.readObject());
            const size_t needed = structType->size + 16;
            alignas(16) uint8_t inlineA[128];
            alignas(16) uint8_t inlineB[128];
            std::unique_ptr<uint8_t[]> heapA;
            std::unique_ptr<uint8_t[]> heapB;
            uint8_t* aPtr = inlineA;
            uint8_t* bPtr = inlineB;
            if (needed > sizeof(inlineA)) {
                heapA.reset(new uint8_t[needed]);
                heapB.reset(new uint8_t[needed]);
                aPtr = heapA.get();
                bPtr = heapB.get();
            }
            const bool trivial = structType->constructed.empty();
            if (trivial) {
                std::memset(aPtr, 0, structType->size);
                std::memset(bPtr, 0, structType->size);
            } else {
                structType->initValue(aPtr);
                structType->initValue(bPtr);
            }
            frame.step(frame.object, aPtr);
            frame.step(frame.object, bPtr);
            bool equal = structType->equalsValue(aPtr, bPtr);
            if (!trivial) {
                structType->destroyValue(aPtr);
                structType->destroyValue(bPtr);
            }
            vm::retBool(result, token == 0x32 ? equal : !equal);
        }

        [[gnu::noinline]] void stepStructMember(Frame& frame, UObject* context, void* result, bool copyArray)
        {
            UProperty* member = cast<UProperty>(frame.readObject());
            UStruct* structType = cast<UStruct>(member->outer);
            const size_t needed = structType->size + 16;
            alignas(16) uint8_t inlineBuf[128];
            std::unique_ptr<uint8_t[]> heapBuf;
            uint8_t* bufPtr = inlineBuf;
            if (needed > sizeof(inlineBuf)) {
                heapBuf.reset(new uint8_t[needed]);
                bufPtr = heapBuf.get();
            }
            const bool trivial = structType->constructed.empty();
            if (trivial) {
                std::memset(bufPtr, 0, structType->size);
            } else {
                structType->initValue(bufPtr);
            }
            frame.propAddr = nullptr;
            frame.step(context, bufPtr);
            uint8_t* address = frame.propAddr ? frame.propAddr + member->offset : nullptr;
            copyStepProperty(member, result, bufPtr + member->offset, copyArray);
            if (!trivial) {
                structType->destroyValue(bufPtr);
            }
            frame.propAddr = address;
            frame.prop = member;
        }

        [[gnu::noinline]] void stepStringToValue(Frame& frame, uint8_t token, void* result)
        {
            std::string value;
            frame.step(frame.object, &value);
            switch (token) {
            case 0x49:
                vm::ret<uint8_t>(result, static_cast<uint8_t>(std::atoi(value.c_str())));
                return;
            case 0x4A:
                vm::ret<int32_t>(result, std::atoi(value.c_str()));
                return;
            case 0x4B:
                vm::retBool(result, iequals(value, "true") || iequals(value, "verdadeiro") || std::atoi(value.c_str()) != 0);
                return;
            case 0x4C:
                vm::ret<float>(result, static_cast<float>(std::atof(value.c_str())));
                return;
            case 0x4D: {
                Vector parsed;
                parseVector(value, parsed);
                vm::ret<Vector>(result, parsed);
                return;
            }
            case 0x4E: {
                Rotator parsed;
                std::sscanf(value.c_str(), "%d,%d,%d", &parsed.pitch, &parsed.yaw, &parsed.roll);
                vm::ret<Rotator>(result, parsed);
                return;
            }
            case 0x5A:
                vm::ret<Name>(result, Name(value));
                return;
            default:
                return;
            }
        }

        [[gnu::noinline]] void stepValueToString(Frame& frame, uint8_t token, void* result)
        {
            switch (token) {
            case 0x52: {
                uint8_t value = 0;
                frame.step(frame.object, &value);
                vm::ret<std::string>(result, std::to_string(value));
                return;
            }
            case 0x53: {
                int32_t value = 0;
                frame.step(frame.object, &value);
                vm::ret<std::string>(result, std::to_string(value));
                return;
            }
            case 0x54: {
                uint32_t value = 0;
                frame.step(frame.object, &value);
                vm::ret<std::string>(result, value ? "True" : "False");
                return;
            }
            case 0x55: {
                float value = 0;
                frame.step(frame.object, &value);
                vm::ret<std::string>(result, floatText(value));
                return;
            }
            case 0x56: {
                UObject* value = nullptr;
                frame.step(frame.object, &value);
                vm::ret<std::string>(result, value ? value->pathName() : "None");
                return;
            }
            case 0x57: {
                Name value;
                frame.step(frame.object, &value);
                vm::ret<std::string>(result, value.str());
                return;
            }
            case 0x58: {
                Vector value;
                frame.step(frame.object, &value);
                char buffer[128];
                std::snprintf(buffer, sizeof(buffer), "%f,%f,%f", static_cast<double>(value.x), static_cast<double>(value.y), static_cast<double>(value.z));
                vm::ret<std::string>(result, buffer);
                return;
            }
            case 0x59: {
                Rotator value;
                frame.step(frame.object, &value);
                char buffer[128];
                std::snprintf(buffer, sizeof(buffer), "%d,%d,%d", value.pitch, value.yaw, value.roll);
                vm::ret<std::string>(result, buffer);
                return;
            }
            default:
                return;
            }
        }

        [[gnu::noinline, noreturn]] void throwUnknownToken(const Frame& frame, uint8_t token)
        {
            throw std::runtime_error("unknown bytecode token " + std::to_string(token) + " in " + (frame.node ? frame.node->pathName() : std::string("?")));
        }
    }

    void Frame::step(UObject* context, void* result, bool copyArray)
    {
        if (vm::fastPropertyStep) {
            const uint8_t token = *code;
            if (token >= 0x60) {
                code++;
                const size_t nativeIndex = (token >= 0x70)
                    ? static_cast<size_t>(token)
                    : static_cast<size_t>(((token - 0x60) << 8) | readByte());
                NativeFunction native = gNativeByIndex[nativeIndex];
                if (native && !gTracing) {
                    native(context, *this, result);
                    return;
                }
                code -= (token >= 0x70) ? 1 : 2;
                stepSlow(context, result, copyArray);
                return;
            }
            switch (token) {
            case 0x00:
            case 0x01:
            case 0x02:
            case 0x29:
                code++;
                stepProperty(*this, token, context, result, copyArray);
                return;
            case 0x04: {
                code++;
                UFunction* function = cast<UFunction>(node);
                if (function && function->returnParm && *code != vm::EX_Nothing) {
                    step(object, locals + function->returnParm->offset, function->returnParm->arrayDim > 1);
                } else {
                    step(object, nullptr);
                }
                code = nullptr;
                return;
            }
            case 0x06:
                code++;
                if (++gRunaway > 10000000) {
                    vm::critical(*this, "Runaway loop detected (over 10000000 iterations)");
                    gRunaway = 0;
                }
                jump(readWord());
                return;
            case 0x07: {
                code++;
                if (++gRunaway > 10000000) {
                    vm::critical(*this, "Runaway loop detected (over 10000000 iterations)");
                    gRunaway = 0;
                }
                uint16_t offset = readWord();
                uint32_t value = 0;
                step(object, &value);
                if (!value) {
                    jump(offset);
                }
                return;
            }
            case 0x08:
                code = nullptr;
                return;
            case 0x0B:
            case 0x15:
                code++;
                return;
            case 0x16:
                return;
            case 0x17:
                code++;
                vm::ret<UObject*>(result, context);
                return;
            case 0x1B: {
                code++;
                Name functionName = readName();
                UFunction* function = vm::findFunction(context, functionName);
                if (!function) {
                    warnFuncNotFound(*this, functionName);
                }
                vm::callFunction(*this, context, function, result);
                return;
            }
            case 0x1C: {
                code++;
                UFunction* function = cast<UFunction>(readObject());
                vm::callFunction(*this, context, function, result);
                return;
            }
            case 0x1D:
                code++;
                vm::ret<int32_t>(result, readInt());
                return;
            case 0x1E:
                code++;
                vm::ret<float>(result, readFloat());
                return;
            case 0x20:
                code++;
                vm::ret<UObject*>(result, readObject());
                return;
            case 0x21:
                code++;
                vm::ret<Name>(result, readName());
                return;
            case 0x24:
                code++;
                vm::ret<uint8_t>(result, readByte());
                return;
            case 0x25:
                code++;
                vm::ret<int32_t>(result, 0);
                return;
            case 0x26:
                code++;
                vm::ret<int32_t>(result, 1);
                return;
            case 0x27:
                code++;
                vm::ret<uint32_t>(result, 1);
                return;
            case 0x28:
                code++;
                vm::ret<uint32_t>(result, 0);
                return;
            case 0x2A:
                code++;
                vm::ret<UObject*>(result, nullptr);
                return;
            case 0x2C:
                code++;
                vm::ret<int32_t>(result, static_cast<int32_t>(readByte()));
                return;
            case 0x3A: {
                code++;
                uint8_t value = 0;
                step(object, &value);
                vm::ret<int32_t>(result, value);
                return;
            }
            case 0x3B: {
                code++;
                uint8_t value = 0;
                step(object, &value);
                vm::retBool(result, value != 0);
                return;
            }
            case 0x3C: {
                code++;
                uint8_t value = 0;
                step(object, &value);
                vm::ret<float>(result, static_cast<float>(value));
                return;
            }
            case 0x3D: {
                code++;
                int32_t value = 0;
                step(object, &value);
                vm::ret<uint8_t>(result, static_cast<uint8_t>(value));
                return;
            }
            case 0x3E: {
                code++;
                int32_t value = 0;
                step(object, &value);
                vm::retBool(result, value != 0);
                return;
            }
            case 0x3F: {
                code++;
                int32_t value = 0;
                step(object, &value);
                vm::ret<float>(result, static_cast<float>(value));
                return;
            }
            case 0x40: {
                code++;
                uint32_t value = 0;
                step(object, &value);
                vm::ret<uint8_t>(result, value ? 1 : 0);
                return;
            }
            case 0x41: {
                code++;
                uint32_t value = 0;
                step(object, &value);
                vm::ret<int32_t>(result, value ? 1 : 0);
                return;
            }
            case 0x42: {
                code++;
                uint32_t value = 0;
                step(object, &value);
                vm::ret<float>(result, value ? 1.0f : 0.0f);
                return;
            }
            case 0x43: {
                code++;
                float value = 0;
                step(object, &value);
                vm::ret<uint8_t>(result, static_cast<uint8_t>(static_cast<int32_t>(value)));
                return;
            }
            case 0x44: {
                code++;
                float value = 0;
                step(object, &value);
                vm::ret<int32_t>(result, static_cast<int32_t>(value));
                return;
            }
            case 0x45: {
                code++;
                float value = 0;
                step(object, &value);
                vm::retBool(result, value != 0);
                return;
            }
            case 0x46: {
                code++;
                UObject* value = nullptr;
                step(object, &value);
                vm::ret<int32_t>(result, value ? 1 : 0);
                return;
            }
            case 0x47: {
                code++;
                UObject* value = nullptr;
                step(object, &value);
                vm::retBool(result, value != nullptr);
                return;
            }
            default:
                break;
            }
        }
        stepSlow(context, result, copyArray);
    }

    void Frame::stepSlow(UObject* context, void* result, bool copyArray)
    {
        uint8_t token = *code++;
        switch (token) {
        case 0x00:
        case 0x01:
        case 0x02:
        case 0x29:
            stepProperty(*this, token, context, result, copyArray);
            return;
        case 0x04: {
            UFunction* function = cast<UFunction>(node);
            if (function && function->returnParm && *code != vm::EX_Nothing) {
                step(object, locals + function->returnParm->offset, function->returnParm->arrayDim > 1);
            } else {
                step(object, nullptr);
            }
            code = nullptr;
            return;
        }
        case 0x05:
            stepSwitch(*this);
            return;
        case 0x06:
            if (++gRunaway > 10000000) {
                vm::critical(*this, "Runaway loop detected (over 10000000 iterations)");
                gRunaway = 0;
            }
            jump(readWord());
            return;
        case 0x07: {
            if (++gRunaway > 10000000) {
                vm::critical(*this, "Runaway loop detected (over 10000000 iterations)");
                gRunaway = 0;
            }
            uint16_t offset = readWord();
            uint32_t value = 0;
            step(object, &value);
            if (!value) {
                jump(offset);
            }
            return;
        }
        case 0x08:
            code = nullptr;
            return;
        case 0x09: {
            uint16_t line = readWord();
            uint32_t value = 0;
            step(object, &value);
            if (!value) {
                stepAssertFailed(*this, line);
            }
            return;
        }
        case 0x0A: {
            uint16_t next = readWord();
            if (next != 0xffff) {
                step(object, nullptr);
            }
            return;
        }
        case 0x0B:
        case 0x15:
            return;
        case 0x0D: {
            Name label;
            step(object, &label);
            vm::gotoLabel(object, label);
            return;
        }
        case 0x0E:
            stepEatString(*this);
            return;
        case 0x0F:
        case 0x14: {
            propAddr = nullptr;
            prop = nullptr;
            step(object, nullptr);
            uint8_t* target = propAddr;
            UProperty* targetProp = prop;
            if (!target || !targetProp) {
                step(object, nullptr);
                return;
            }
            nullContext = nullptr;
            step(object, target);
            if (nullContext == target) {
                targetProp->clear(target);
            } else if (targetProp->type == PropType::Object) {
                if (!(targetProp->outer && (targetProp->outer->typeBits & OBJ_Function)) || targetProp->isDestroyRelation) {
                    UObject* assigned = nullptr;
                    std::memcpy(&assigned, target, sizeof(assigned));
                    if (assigned) {
                        assigned->everReferenced = true;
                        if (targetProp->isDestroyRelation) {
                            assigned->destroyRelationMask |= 3;
                        }
                    }
                }
            }
            nullContext = nullptr;
            return;
        }
        case 0x11:
            stepNewObject(*this, context, result);
            return;
        case 0x12: {
            UObject* classObject = nullptr;
            step(object, &classObject);
            UClass* contextClass = cast<UClass>(classObject);
            if (contextClass) {
                objects::ensureLoaded(contextClass);
                contextClass->linkClass();
                code += 3;
                step(contextClass->defaultObject, result, copyArray);
            } else {
                stepNullClassContext(*this, result);
            }
            return;
        }
        case 0x13: {
            UClass* target = cast<UClass>(readObject());
            UObject* value = nullptr;
            step(object, &value);
            UClass* valueClass = cast<UClass>(value);
            vm::ret<UObject*>(result, (valueClass && target && valueClass->isChildOf(target)) ? valueClass : nullptr);
            return;
        }
        case 0x16:
            code--;
            return;
        case 0x17:
            vm::ret<UObject*>(result, context);
            return;
        case 0x18:
            readWord();
            step(object, result, copyArray);
            return;
        case 0x19: {
            UObject* newContext = nullptr;
            step(context, &newContext);
            if (newContext) {
                code += 3;
                step(newContext, result, copyArray);
            } else {
                stepAccessedNone(*this, result);
            }
            return;
        }
        case 0x1A: {
            int32_t index = 0;
            step(object, &index);
            propAddr = nullptr;
            prop = nullptr;
            step(context, nullptr);
            UProperty* property = prop;
            uint8_t* base = propAddr;
            if (!property || !base) {
                return;
            }
            if (index < 0 || index >= property->arrayDim) {
                warnArrayBounds(*this, index, property->arrayDim);
                index = std::clamp(index, 0, property->arrayDim - 1);
            }
            uint8_t* address = base + static_cast<size_t>(index) * property->elementSize();
            propAddr = address;
            prop = property;
            if (result) {
                property->copy(static_cast<uint8_t*>(result), address);
            }
            return;
        }
        case 0x1B: {
            Name functionName = readName();
            UFunction* function = vm::findFunction(context, functionName);
            if (!function) {
                warnFuncNotFound(*this, functionName);
            }
            vm::callFunction(*this, context, function, result);
            return;
        }
        case 0x1C: {
            UFunction* function = cast<UFunction>(readObject());
            vm::callFunction(*this, context, function, result);
            return;
        }
        case 0x38: {
            Name functionName = readName();
            UFunction* function = vm::findFunction(context, functionName, true);
            vm::callFunction(*this, context, function, result);
            return;
        }
        case 0x1D:
            vm::ret<int32_t>(result, readInt());
            return;
        case 0x1E:
            vm::ret<float>(result, readFloat());
            return;
        case 0x1F: {
            const char* text = reinterpret_cast<const char*>(code);
            size_t length = std::strlen(text);
            code += length + 1;
            if (result) {
                static_cast<std::string*>(result)->assign(text, length);
            }
            return;
        }
        case 0x34:
            stepUnicodeConst(*this, result);
            return;
        case 0x20:
            vm::ret<UObject*>(result, readObject());
            return;
        case 0x21:
            vm::ret<Name>(result, readName());
            return;
        case 0x22: {
            Rotator value;
            value.pitch = readInt();
            value.yaw = readInt();
            value.roll = readInt();
            vm::ret<Rotator>(result, value);
            return;
        }
        case 0x23: {
            Vector value;
            value.x = readFloat();
            value.y = readFloat();
            value.z = readFloat();
            vm::ret<Vector>(result, value);
            return;
        }
        case 0x24:
            vm::ret<uint8_t>(result, readByte());
            return;
        case 0x25:
            vm::ret<int32_t>(result, 0);
            return;
        case 0x26:
            vm::ret<int32_t>(result, 1);
            return;
        case 0x27:
            vm::ret<uint32_t>(result, 1);
            return;
        case 0x28:
            vm::ret<uint32_t>(result, 0);
            return;
        case 0x2A:
            vm::ret<UObject*>(result, nullptr);
            return;
        case 0x2B:
            readByte();
            step(object, result, copyArray);
            return;
        case 0x2C:
            vm::ret<int32_t>(result, static_cast<int32_t>(readByte()));
            return;
        case 0x2D:
            step(context, result, copyArray);
            return;
        case 0x2E: {
            UClass* target = cast<UClass>(readObject());
            UObject* value = nullptr;
            step(object, &value);
            vm::ret<UObject*>(result, (value && target && value->isA(target)) ? value : nullptr);
            return;
        }
        case 0x2F:
            step(object, result, copyArray);
            return;
        case 0x30:
        case 0x31:
            return;
        case 0x32:
        case 0x33:
            stepStructCompare(*this, token, result);
            return;
        case 0x36:
            stepStructMember(*this, context, result, copyArray);
            return;
        case 0x39: {
            Rotator value;
            step(object, &value);
            vm::ret<Vector>(result, rotationVector(value));
            return;
        }
        case 0x3A: {
            uint8_t value = 0;
            step(object, &value);
            vm::ret<int32_t>(result, value);
            return;
        }
        case 0x3B: {
            uint8_t value = 0;
            step(object, &value);
            vm::retBool(result, value != 0);
            return;
        }
        case 0x3C: {
            uint8_t value = 0;
            step(object, &value);
            vm::ret<float>(result, static_cast<float>(value));
            return;
        }
        case 0x3D: {
            int32_t value = 0;
            step(object, &value);
            vm::ret<uint8_t>(result, static_cast<uint8_t>(value));
            return;
        }
        case 0x3E: {
            int32_t value = 0;
            step(object, &value);
            vm::retBool(result, value != 0);
            return;
        }
        case 0x3F: {
            int32_t value = 0;
            step(object, &value);
            vm::ret<float>(result, static_cast<float>(value));
            return;
        }
        case 0x40: {
            uint32_t value = 0;
            step(object, &value);
            vm::ret<uint8_t>(result, value ? 1 : 0);
            return;
        }
        case 0x41: {
            uint32_t value = 0;
            step(object, &value);
            vm::ret<int32_t>(result, value ? 1 : 0);
            return;
        }
        case 0x42: {
            uint32_t value = 0;
            step(object, &value);
            vm::ret<float>(result, value ? 1.0f : 0.0f);
            return;
        }
        case 0x43: {
            float value = 0;
            step(object, &value);
            vm::ret<uint8_t>(result, static_cast<uint8_t>(static_cast<int32_t>(value)));
            return;
        }
        case 0x44: {
            float value = 0;
            step(object, &value);
            vm::ret<int32_t>(result, static_cast<int32_t>(value));
            return;
        }
        case 0x45: {
            float value = 0;
            step(object, &value);
            vm::retBool(result, value != 0);
            return;
        }
        case 0x46: {
            UObject* value = nullptr;
            step(object, &value);
            vm::ret<int32_t>(result, value ? 1 : 0);
            return;
        }
        case 0x47: {
            UObject* value = nullptr;
            step(object, &value);
            vm::retBool(result, value != nullptr);
            return;
        }
        case 0x48: {
            Name value;
            step(object, &value);
            vm::retBool(result, !value.none());
            return;
        }
        case 0x49:
        case 0x4A:
        case 0x4B:
        case 0x4C:
        case 0x4D:
        case 0x4E:
        case 0x5A:
            stepStringToValue(*this, token, result);
            return;
        case 0x4F: {
            Vector value;
            step(object, &value);
            vm::retBool(result, !value.zero());
            return;
        }
        case 0x50: {
            Vector value;
            step(object, &value);
            vm::ret<Rotator>(result, vectorRotation(value));
            return;
        }
        case 0x51: {
            Rotator value;
            step(object, &value);
            vm::retBool(result, value.pitch != 0 || value.yaw != 0 || value.roll != 0);
            return;
        }
        case 0x52:
        case 0x53:
        case 0x54:
        case 0x55:
        case 0x56:
        case 0x57:
        case 0x58:
        case 0x59:
            stepValueToString(*this, token, result);
            return;
        default:
            break;
        }

        int32_t nativeIndex = -1;
        if (token >= 0x70) {
            nativeIndex = token;
        } else if (token >= 0x60) {
            nativeIndex = ((token - 0x60) << 8) | readByte();
        }
        if (nativeIndex < 0) {
            throwUnknownToken(*this, token);
        }
        NativeFunction native = gNativeByIndex[static_cast<size_t>(nativeIndex)];
        if (native && !gTracing) {
            native(context, *this, result);
            return;
        }
        UFunction* function = gNativeIndexFuncs[static_cast<size_t>(nativeIndex)];
        if (!native) {
            native = unimplementedNative;
        }
        callNative(*this, context, function, native, result);
    }

    namespace vm {
        void registerNative(int32_t index, NativeFunction function)
        {
            gNativeByIndex[static_cast<size_t>(index)] = function;
        }

        void registerNative(std::string_view className, std::string_view functionName, NativeFunction function)
        {
            nativeMaps().byName[lowerKey(className) + "." + lowerKey(functionName)] = function;
        }

        uint64_t hashScriptBytes(const std::vector<uint8_t>& script)
        {
            uint64_t hash = 14695981039346656037ULL;
            for (uint8_t b : script) {
                hash ^= b;
                hash *= 1099511628211ULL;
            }
            return hash;
        }

        void registerScriptOverride(std::string_view className, std::string_view functionName, NativeFunction function, size_t expectedScriptSize, uint64_t expectedScriptHash)
        {
            nativeMaps().scriptOverrides[lowerKey(className) + "." + lowerKey(functionName)] = { function, expectedScriptSize, expectedScriptHash };
        }

        void registerOptionalScriptOverride(std::string_view className, std::string_view functionName, NativeFunction function, size_t expectedScriptSize, uint64_t expectedScriptHash)
        {
            nativeMaps().optionalScriptOverrides[lowerKey(className) + "." + lowerKey(functionName)] = { function, expectedScriptSize, expectedScriptHash };
        }

        void setOptionalScriptOverridesEnabled(bool enabled)
        {
            auto& maps = nativeMaps();
            maps.optionalOverridesEnabled = enabled;
            for (const auto& entry : maps.linkedOptionalOverrides) {
                UFunction* fn = entry.first;
                if (!fn) {
                    continue;
                }
                if (enabled) {
                    fn->native = entry.second;
                    fn->functionFlags |= FUNC_Native;
                } else {
                    fn->native = nullptr;
                    fn->functionFlags &= ~FUNC_Native;
                }
            }
        }

        NativeFunction findScriptOverride(UFunction* function)
        {
            auto& maps = nativeMaps();
            auto& overrides = maps.scriptOverrides;
            auto& optOverrides = maps.optionalScriptOverrides;
            if (!function || (overrides.empty() && optOverrides.empty()) || !function->outer) {
                return nullptr;
            }
            std::string key;
            if (UClass* cls = cast<UClass>(function->outer)) {
                key = lowerKey(cls->name.str()) + "." + lowerKey(function->name.str());
            } else if (UState* st = cast<UState>(function->outer)) {
                UObject* owner = st->outer;
                while (owner && !cast<UClass>(owner)) {
                    owner = owner->outer;
                }
                if (owner) {
                    key = lowerKey(owner->name.str()) + "." + lowerKey(st->name.str()) + "." + lowerKey(function->name.str());
                }
            }
            if (key.empty()) {
                return nullptr;
            }
            bool isOptional = false;
            auto it = overrides.find(key);
            if (it == overrides.end()) {
                it = optOverrides.find(key);
                isOptional = true;
            }
            const auto& targetMap = isOptional ? optOverrides : overrides;
            if (it == targetMap.end()) {
                return nullptr;
            }
            const ScriptOverrideEntry& entry = it->second;
            const uint64_t actualHash = hashScriptBytes(function->script);
            if (entry.expectedSize != 0) {
                if (function->script.size() != entry.expectedSize || actualHash != entry.expectedHash) {
                    return nullptr;
                }
                if (isOptional) {
                bool recorded = false;
                for (const auto& linked : maps.linkedOptionalOverrides) {
                    if (linked.first == function) {
                        recorded = true;
                        break;
                    }
                }
                if (!recorded) {
                    maps.linkedOptionalOverrides.push_back({ function, entry.fn });
                }
                return maps.optionalOverridesEnabled ? entry.fn : nullptr;
            }
            return entry.fn;
            }
#ifdef __ANDROID__
            __android_log_print(ANDROID_LOG_INFO, "OpenDE_Override", "%s size=%zu hash=0x%016llxULL",
                key.c_str(), function->script.size(), static_cast<unsigned long long>(actualHash));
#endif
            if (isOptional) {
                bool recorded = false;
                for (const auto& linked : maps.linkedOptionalOverrides) {
                    if (linked.first == function) {
                        recorded = true;
                        break;
                    }
                }
                if (!recorded) {
                    maps.linkedOptionalOverrides.push_back({ function, entry.fn });
                }
                return maps.optionalOverridesEnabled ? entry.fn : nullptr;
            }
            return entry.fn;
        }

        NativeFunction bindNative(UFunction* function)
        {
            if (function->nativeIndex > 0 && function->nativeIndex < 4096) {
                gNativeIndexFuncs[function->nativeIndex] = function;
                NativeFunction native = gNativeByIndex[function->nativeIndex];
                if (native) {
                    return native;
                }
            }
            UObject* owner = function->outer;
            while (owner && !cast<UClass>(owner)) {
                owner = owner->outer;
            }
            if (owner) {
                auto& byName = nativeMaps().byName;
                auto it = byName.find(lowerKey(owner->name.str()) + "." + lowerKey(function->name.str()));
                if (it != byName.end()) {
                    if (function->nativeIndex > 0 && function->nativeIndex < 4096) {
                        gNativeByIndex[function->nativeIndex] = it->second;
                    }
                    return it->second;
                }
            }
            return unimplementedNative;
        }

        uint32_t assertionFailures()
        {
            return gAssertionFailures;
        }

        CriticalHandler& criticalHandler()
        {
            static CriticalHandler handler = [](const std::string& message) {
                std::fprintf(stderr, "Critical Error: %s\n", message.c_str());
                std::fflush(stderr);
                std::_Exit(1);
            };
            return handler;
        }

        CriticalHandler setCriticalHandler(CriticalHandler handler)
        {
            CriticalHandler previous = criticalHandler();
            criticalHandler() = std::move(handler);
            return previous;
        }

        void critical(const Frame& frame, const std::string& message)
        {
            std::string text = frame.object ? frame.object->fullName() : std::string("None");
            if (frame.node) {
                bool state = cast<UState>(frame.node) && !cast<UFunction>(frame.node);
                char offset[16];
                long position = frame.code ? static_cast<long>(frame.code - frame.node->script.data()) : 0;
                std::snprintf(offset, sizeof(offset), "%04lX", static_cast<unsigned long>(position));
                text += std::string(" (") + (state ? "State " : "Function ") + frame.node->pathName() + ":" + offset + ")";
            }
            criticalHandler()(text + " " + message);
        }

        void fatal(const std::string& message)
        {
            criticalHandler()(message);
        }

        void resetRunaway()
        {
            gRunaway = 0;
            gCallDepth = 0;
        }

        void invalidatePropertyCache()
        {
            std::memset(gPropCache, 0, sizeof(gPropCache));
        }

        void warn(const Frame& frame, const std::string& message)
        {
            static int count = 0;
            if (count++ > 2000) {
                return;
            }
            std::string where = frame.node ? frame.node->pathName() : std::string("?");
            std::string who = frame.object ? frame.object->name.str() : std::string("?");
            std::fprintf(stderr, "script warning: %s (%s in %s)\n", message.c_str(), who.c_str(), where.c_str());
        }

        void startProfile(int frames)
        {
            gVmProfStats.clear();
            gVmProfChildNs.clear();
            gVmProfTotalFrames = std::max(frames, 1);
            gVmProfFramesLeft = gVmProfTotalFrames;
        }

        bool finishProfileFrame(std::string& outReport)
        {
            if (gVmProfFramesLeft <= 0) {
                return false;
            }
            gVmProfFramesLeft--;
            if (gVmProfFramesLeft > 0) {
                return false;
            }
            struct Row {
                UStruct* node;
                VmProfEntry entry;
            };
            std::vector<Row> rows;
            rows.reserve(gVmProfStats.size());
            int64_t totalSelfNs = 0;
            for (const auto& [node, entry] : gVmProfStats) {
                totalSelfNs += entry.selfNs;
                rows.push_back({ node, entry });
            }
            std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
                return a.entry.selfNs > b.entry.selfNs;
            });
            const double invFrames = 1.0 / static_cast<double>(std::max(gVmProfTotalFrames, 1));
            char line[512];
            std::snprintf(line, sizeof(line), "frames=%d totalSelf=%.3fms/f entries=%zu",
                gVmProfTotalFrames, static_cast<double>(totalSelfNs) * 1e-6 * invFrames, rows.size());
            outReport = line;
            const size_t limit = std::min<size_t>(rows.size(), 25);
            for (size_t i = 0; i < limit; i++) {
                const Row& r = rows[i];
                std::string path = r.node ? r.node->pathName() : std::string("?");
                std::snprintf(line, sizeof(line), "\n  %2zu. %s: self=%.3fms/f incl=%.3fms/f calls=%.1f/f",
                    i + 1, path.c_str(),
                    static_cast<double>(r.entry.selfNs) * 1e-6 * invFrames,
                    static_cast<double>(r.entry.inclNs) * 1e-6 * invFrames,
                    static_cast<double>(r.entry.calls) * invFrames);
                outReport += line;
            }
            gVmProfStats.clear();
            gVmProfChildNs.clear();
            return true;
        }

        void execute(Frame& frame)
        {
            const uint8_t* end = frame.node->script.data() + frame.node->script.size();
            Frame* saved = gCurrentFrame;
            gCurrentFrame = &frame;
            if (__builtin_expect(gVmProfFramesLeft <= 0, 1)) {
                while (frame.code && frame.code < end) {
                    frame.step(frame.object, nullptr);
                }
            } else {
                struct ProfGuard {
                    UStruct* node;
                    std::chrono::steady_clock::time_point t0;
                    ~ProfGuard()
                    {
                        const int64_t elapsedNs = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
                        int64_t childNs = 0;
                        if (!gVmProfChildNs.empty()) {
                            childNs = gVmProfChildNs.back();
                            gVmProfChildNs.pop_back();
                        }
                        if (!gVmProfChildNs.empty()) {
                            gVmProfChildNs.back() += elapsedNs;
                        }
                        auto& entry = gVmProfStats[node];
                        entry.calls++;
                        entry.inclNs += elapsedNs;
                        entry.selfNs += std::max<int64_t>(0, elapsedNs - childNs);
                    }
                };
                gVmProfChildNs.push_back(0);
                ProfGuard guard { frame.node, std::chrono::steady_clock::now() };
                while (frame.code && frame.code < end) {
                    frame.step(frame.object, nullptr);
                }
            }
            gCurrentFrame = saved;
        }

        void callFunction(Frame& stack, UObject* context, UFunction* function, void* result)
        {
            if (!function) {
                while (*stack.code != EX_EndFunctionParms) {
                    stack.step(stack.object, nullptr);
                }
                stack.code++;
                return;
            }
            if (function->functionFlags & FUNC_Native) {
                if (!function->native) {
                    function->native = bindNative(function);
                }
                callNative(stack, context, function, function->native, result);
                return;
            }
            if (!function->linked) {
                objects::ensureLoaded(function);
                function->link();
            }

            if (gCallDepth > 250) {
                critical(stack, "Infinite script recursion (250 calls) detected");
                while (*stack.code != EX_EndFunctionParms) {
                    stack.step(stack.object, nullptr);
                }
                stack.code++;
                return;
            }

            alignas(16) uint8_t inlineLocals[256];
            std::unique_ptr<uint8_t[]> heapLocals;
            const size_t needed = function->size + 16;
            uint8_t* localsPtr = inlineLocals;
            if (needed > sizeof(inlineLocals)) {
                heapLocals.reset(new uint8_t[needed]);
                localsPtr = heapLocals.get();
            }
            if (function->constructed.empty()) {
                std::memset(localsPtr, 0, function->size);
            } else {
                function->initValue(localsPtr);
            }

            struct OutParm {
                uint8_t* address;
                UProperty* property;
            };

            OutParm outs[32];
            size_t outCount = 0;
            for (UProperty* param : function->params) {
                if (*stack.code == EX_EndFunctionParms) {
                    break;
                }
                uint8_t* slot = localsPtr + param->offset;
                stack.nullContext = nullptr;
                const bool copyArray = param->arrayDim > 1;
                if (param->propertyFlags & CPF_OutParm) {
                    stack.propAddr = nullptr;
                    stack.step(stack.object, slot, copyArray);
                    if (stack.propAddr && outCount < 32) {
                        outs[outCount++] = { stack.propAddr, param };
                    }
                } else {
                    stack.step(stack.object, slot, copyArray);
                }
                if (stack.nullContext == slot) {
                    param->clear(slot);
                }
                stack.nullContext = nullptr;
            }
            if (*stack.code == EX_EndFunctionParms) {
                stack.code++;
            } else {
                warnMissingEndParms(stack, function);
            }

            traceCall("call", context, function);
            uint32_t singular = function->functionFlags & FUNC_Singular;
            if (context && (!context->stateFrame || isProbing(context, function->name)) && !(singular && context->singular)) {
                Frame frame;
                frame.object = context;
                frame.node = function;
                frame.code = function->script.data();
                frame.locals = localsPtr;
                frame.previous = &stack;
                if (singular) {
                    context->singular = true;
                }
                gCallDepth++;
                try {
                    if (function->scriptOverride) {
                        frame.code = function->stub.data();
                        callNative(frame, context, function, function->scriptOverride, function->returnParm ? localsPtr + function->returnParm->offset : nullptr);
                    } else {
                        execute(frame);
                    }
                } catch (...) {
                    gCallDepth--;
                    if (singular) {
                        context->singular = false;
                    }
                    function->destroyValue(localsPtr);
                    throw;
                }
                gCallDepth--;
                if (singular) {
                    context->singular = false;
                }
            }

            for (size_t i = outCount; i > 0; i--) {
                outs[i - 1].property->copyAll(outs[i - 1].address, localsPtr + outs[i - 1].property->offset);
                if (outs[i - 1].property->type == PropType::Object) {
                    for (int32_t k = 0; k < outs[i - 1].property->arrayDim; ++k) {
                        UObject* assigned = nullptr;
                        std::memcpy(&assigned, outs[i - 1].address + static_cast<size_t>(k) * sizeof(UObject*), sizeof(assigned));
                        if (assigned) {
                            assigned->everReferenced = true;
                        }
                    }
                }
            }
            if (result && function->returnParm) {
                function->returnParm->copyAll(static_cast<uint8_t*>(result), localsPtr + function->returnParm->offset);
            }
            if (!function->constructed.empty()) {
                function->destroyValue(localsPtr);
            }
        }

        int32_t probeIndex(Name eventName)
        {
            static const std::vector<int8_t> lookup = [] {
                uint32_t maxIdx = 0;
                Name names[64];
                for (int32_t i = 0; i < 64; i++) {
                    names[i] = Name(probeNames[i]);
                    if (names[i].index() > maxIdx) {
                        maxIdx = names[i].index();
                    }
                }
                std::vector<int8_t> table(static_cast<size_t>(maxIdx) + 1, -1);
                for (int32_t i = 0; i < 64; i++) {
                    table[names[i].index()] = static_cast<int8_t>(i);
                }
                return table;
            }();
            uint32_t idx = eventName.index();
            return idx < lookup.size() ? static_cast<int32_t>(lookup[idx]) : -1;
        }

        StateFrame& stateFrame(UObject* object)
        {
            if (!object->stateFrame) {
                object->stateFrame = std::make_unique<StateFrame>();
                object->stateFrame->object = object;
                object->stateFrame->node = object->cls;
            }
            return *object->stateFrame;
        }

        UFunction* findFunction(UObject* object, Name functionName, bool global)
        {
            if (!object || !object->cls) {
                return nullptr;
            }
            if (!global && object->stateFrame && object->stateFrame->state) {
                UFunction* function = object->stateFrame->state->findStateFunction(functionName);
                if (function) {
                    return function;
                }
            }
            return object->cls->findFunction(functionName);
        }

        bool isProbing(UObject* object, Name functionName)
        {
            int32_t probe = probeIndex(functionName);
            if (probe < 0 || !object->stateFrame) {
                return true;
            }
            StateFrame& frame = *object->stateFrame;
            if (frame.disabledProbes & (1ull << probe)) {
                return false;
            }
            return !frame.state || (frame.state->ignoreMask & (1ull << probe));
        }

        UFunction* findEvent(UObject* object, Name eventName)
        {
            if (!object || object->destroyed || !isProbing(object, eventName)) {
                return nullptr;
            }
            return findFunction(object, eventName);
        }

        Name stateName(UObject* object)
        {
            if (!object->stateFrame || !object->stateFrame->state) {
                return Name();
            }
            return object->stateFrame->state->name;
        }

        bool gotoLabel(UObject* object, Name label)
        {
            StateFrame& frame = stateFrame(object);
            for (UState* source = frame.state; source; source = cast<UState>(source->superField)) {
                objects::ensureLoaded(source);
                if (source->labelTableOffset == 0xffff || source->labelTableOffset >= source->script.size()) {
                    continue;
                }
                const uint8_t* entry = source->script.data() + source->labelTableOffset;
                while (true) {
                    uint32_t labelName;
                    uint32_t offset;
                    std::memcpy(&labelName, entry, 4);
                    std::memcpy(&offset, entry + 4, 4);
                    entry += 8;
                    if (labelName == 0) {
                        break;
                    }
                    if (Name::fromIndex(labelName) == label) {
                        frame.node = source;
                        frame.code = source->script.data() + offset;
                        frame.latentAction = 0;
                        return true;
                    }
                }
            }
            return false;
        }

        bool gotoState(UObject* object, Name newStateName, Name label)
        {
            StateFrame& frame = stateFrame(object);
            UState* newState = nullptr;
            if (newStateName == Name("Auto")) {
                for (UClass* cls = object->cls; cls && !newState; cls = cls->superClass()) {
                    for (UField* child = cls->children; child; child = child->next) {
                        UState* state = cast<UState>(child);
                        if (state && !cast<UFunction>(child) && (state->stateFlags & STATE_Auto)) {
                            newState = object->cls->findState(state->name);
                            break;
                        }
                    }
                }
            } else if (!newStateName.none()) {
                newState = object->cls->findState(newStateName);
            }
            frame.latentAction = 0;
            UState* oldState = frame.state;
            if (oldState && oldState != newState && !frame.inEndState) {
                frame.stateChanged = false;
                frame.inEndState = true;
                event(object, Name("EndState"));
                frame.inEndState = false;
                if (frame.stateChanged) {
                    return false;
                }
            }
            frame.state = newState;
            frame.node = newState ? static_cast<UStruct*>(newState) : static_cast<UStruct*>(object->cls);
            frame.code = nullptr;
            frame.disabledProbes = 0;
            if (newState && newState != oldState) {
                frame.stateChanged = false;
                event(object, Name("BeginState"));
                if (frame.stateChanged) {
                    return false;
                }
            }
            if (!newState) {
                return false;
            }
            frame.stateChanged = true;
            gotoLabel(object, label.none() ? Name("Begin") : label);
            return true;
        }

        void runStateCode(UObject* object)
        {
            if (!object->stateFrame) {
                return;
            }
            StateFrame& frame = *object->stateFrame;
            if (!frame.code || frame.latentAction != 0 || frame.running || object->destroyed) {
                return;
            }
            frame.running = true;
            Frame* saved = gCurrentFrame;
            gCurrentFrame = &frame;
            UState* lastState = frame.state;
            int32_t stateChanges = 0;
            try {
                while (frame.code && frame.latentAction == 0 && !object->destroyed) {
                    const uint8_t* end = frame.node->script.data() + frame.node->script.size();
                    if (frame.code >= end) {
                        frame.code = nullptr;
                        break;
                    }
                    frame.step(object, nullptr);
                    if (frame.state != lastState) {
                        lastState = frame.state;
                        if (++stateChanges > 4) {
                            break;
                        }
                    }
                }
            } catch (const std::exception& error) {
                std::fprintf(stderr, "script error in state code of %s: %s\n", object->name.c_str(), error.what());
                frame.code = nullptr;
            }
            gCurrentFrame = saved;
            frame.running = false;
        }

        void restoreState(UObject* object, UState* state, UStruct* node, int32_t offset, uint64_t)
        {
            if (!state) {
                return;
            }
            StateFrame& frame = stateFrame(object);
            frame.state = cast<UClass>(state) ? nullptr : state;
            frame.node = node ? node : state;
            frame.code = nullptr;
            if (node && offset >= 0 && static_cast<size_t>(offset) < node->script.size()) {
                frame.code = node->script.data() + offset;
            }
        }

        void disable(UObject* object, Name eventName)
        {
            int32_t probe = probeIndex(eventName);
            if (probe >= 0) {
                stateFrame(object).disabledProbes |= 1ull << probe;
            }
        }

        void enable(UObject* object, Name eventName)
        {
            int32_t probe = probeIndex(eventName);
            if (probe >= 0) {
                stateFrame(object).disabledProbes &= ~(1ull << probe);
            }
        }

        bool getBool(Frame& stack)
        {
            uint32_t value = 0;
            stack.step(stack.object, &value);
            return value != 0;
        }

        bool getBoolOpt(Frame& stack, bool fallback)
        {
            uint32_t value = fallback ? 1 : 0;
            if (*stack.code == EX_EndFunctionParms) {
                return fallback;
            }
            stack.step(stack.object, &value);
            return value != 0;
        }

        uint16_t getSkip(Frame& stack)
        {
            if (*stack.code == EX_Skip) {
                stack.code++;
                return stack.readWord();
            }
            return 0;
        }

        void finish(Frame& stack)
        {
            if (*stack.code == EX_EndFunctionParms) {
                stack.code++;
            }
        }

        void iterate(Frame& stack, const std::function<bool()>& next)
        {
            uint16_t endOffset = stack.readWord();
            const uint8_t* start = stack.code;
            while (true) {
                if (!next()) {
                    stack.jump(static_cast<uint16_t>(endOffset + 1));
                    return;
                }
                uint8_t token = 0;
                while (stack.code && (token = *stack.code) != EX_IteratorPop && token != EX_IteratorNext) {
                    stack.step(stack.object, nullptr);
                }
                if (!stack.code) {
                    return;
                }
                stack.code++;
                if (token == EX_IteratorPop) {
                    return;
                }
                stack.code = start;
            }
        }

        Call::Call(UObject* target, Name functionName)
            : Call(target, findEvent(target, functionName))
        {
        }

        Call::Call(UObject* target, UFunction* callee)
            : object(target)
            , function(callee)
        {
            if (!callee || !target || target->destroyed) {
                function = nullptr;
                return;
            }
            if (!callee->linked) {
                objects::ensureLoaded(callee);
                callee->link();
            }
            if (skipNoopCalls && callee->isNoop && !callee->scriptOverride) {
                function = nullptr;
                return;
            }
            size_t needed = callee->size + 16;
            if (needed <= InlineBufferSize) {
                bufferPtr = inlineBuffer;
            } else {
                heapBuffer.resize(needed);
                bufferPtr = heapBuffer.data();
            }
            if (callee->constructed.empty()) {
                std::memset(bufferPtr, 0, needed);
            } else {
                callee->initValue(bufferPtr);
                std::memset(bufferPtr + callee->size, 0, 16);
            }
        }

        Call::~Call()
        {
            if (function && bufferPtr && !function->constructed.empty()) {
                function->destroyValue(bufferPtr);
            }
        }

        bool Call::valid() const
        {
            return function != nullptr;
        }

        UProperty* Call::nextParam()
        {
            if (!function || argument >= function->params.size()) {
                return nullptr;
            }
            return function->params[argument++];
        }

        uint8_t* Call::parameter(size_t index)
        {
            if (!function || index >= function->params.size()) {
                return nullptr;
            }
            return bufferPtr + function->params[index]->offset;
        }

        uint8_t* Call::returnValue()
        {
            if (!function || !function->returnParm) {
                return nullptr;
            }
            return bufferPtr + function->returnParm->offset;
        }

        Call& Call::obj(UObject* value)
        {
            if (UProperty* param = nextParam()) {
                *reinterpret_cast<UObject**>(bufferPtr + param->offset) = value;
            }
            return *this;
        }

        Call& Call::f(float value)
        {
            if (UProperty* param = nextParam()) {
                *reinterpret_cast<float*>(bufferPtr + param->offset) = value;
            }
            return *this;
        }

        Call& Call::i(int32_t value)
        {
            if (UProperty* param = nextParam()) {
                if (param->type == PropType::Byte) {
                    bufferPtr[param->offset] = static_cast<uint8_t>(value);
                } else {
                    *reinterpret_cast<int32_t*>(bufferPtr + param->offset) = value;
                }
            }
            return *this;
        }

        Call& Call::b(bool value)
        {
            if (UProperty* param = nextParam()) {
                *reinterpret_cast<uint32_t*>(bufferPtr + param->offset) = value ? 1 : 0;
            }
            return *this;
        }

        Call& Call::byte(uint8_t value)
        {
            if (UProperty* param = nextParam()) {
                bufferPtr[param->offset] = value;
            }
            return *this;
        }

        Call& Call::n(Name value)
        {
            if (UProperty* param = nextParam()) {
                *reinterpret_cast<Name*>(bufferPtr + param->offset) = value;
            }
            return *this;
        }

        Call& Call::s(const std::string& value)
        {
            if (UProperty* param = nextParam()) {
                *reinterpret_cast<std::string*>(bufferPtr + param->offset) = value;
            }
            return *this;
        }

        Call& Call::v(const Vector& value)
        {
            if (UProperty* param = nextParam()) {
                *reinterpret_cast<Vector*>(bufferPtr + param->offset) = value;
            }
            return *this;
        }

        Call& Call::r(const Rotator& value)
        {
            if (UProperty* param = nextParam()) {
                *reinterpret_cast<Rotator*>(bufferPtr + param->offset) = value;
            }
            return *this;
        }

        Call& Call::skip()
        {
            nextParam();
            return *this;
        }

        void Call::run()
        {
            if (!function || !object || object->destroyed) {
                return;
            }
            Frame stub;
            stub.object = object;
            stub.node = function;
            stub.locals = bufferPtr;
            stub.code = function->stub.data();
            if (function->functionFlags & FUNC_Native) {
                if (!function->native) {
                    function->native = bindNative(function);
                }
                callNative(stub, object, function, function->native, returnValue());
                return;
            }
            uint32_t singular = function->functionFlags & FUNC_Singular;
            if (!isProbing(object, function->name) || (singular && object->singular)) {
                return;
            }
            traceCall("event", object, function);
            Frame frame;
            frame.object = object;
            frame.node = function;
            frame.code = function->script.data();
            frame.locals = bufferPtr;
            frame.previous = gCurrentFrame;
            if (gCallDepth > 250) {
                critical(frame, "Infinite script recursion (250 calls) detected");
                return;
            }
            if (singular) {
                object->singular = true;
            }
            gCallDepth++;
            try {
                if (function->scriptOverride) {
                    frame.code = function->stub.data();
                    callNative(frame, object, function, function->scriptOverride, returnValue());
                } else {
                    execute(frame);
                }
            } catch (const std::exception& error) {
                std::fprintf(stderr, "script error in %s: %s\n", function->pathName().c_str(), error.what());
            }
            gCallDepth--;
            if (singular) {
                object->singular = false;
            }
        }

        bool event(UObject* object, Name eventName)
        {
            Call call(object, eventName);
            if (!call.valid()) {
                return false;
            }
            call.run();
            return true;
        }
    }
}
