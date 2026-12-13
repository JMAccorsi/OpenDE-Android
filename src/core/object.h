#pragma once

#include "core/name.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace dx {
    class UClass;
    class UStruct;
    class UFunction;
    class UState;
    class UProperty;
    class UEnum;
    class Linker;
    class Reader;
    struct Frame;
    struct StateFrame;

    constexpr uint32_t RF_Transactional = 0x00000001;
    constexpr uint32_t RF_Public = 0x00000004;
    constexpr uint32_t RF_Transient = 0x00004000;
    constexpr uint32_t RF_Standalone = 0x00080000;
    constexpr uint32_t RF_NotForClient = 0x00100000;
    constexpr uint32_t RF_NotForServer = 0x00200000;
    constexpr uint32_t RF_NotForEdit = 0x00400000;
    constexpr uint32_t RF_HasStackFlag = 0x02000000;
    constexpr uint32_t RF_Native = 0x04000000;

    constexpr uint32_t FUNC_Final = 0x00000001;
    constexpr uint32_t FUNC_Defined = 0x00000002;
    constexpr uint32_t FUNC_Iterator = 0x00000004;
    constexpr uint32_t FUNC_Latent = 0x00000008;
    constexpr uint32_t FUNC_PreOperator = 0x00000010;
    constexpr uint32_t FUNC_Singular = 0x00000020;
    constexpr uint32_t FUNC_Net = 0x00000040;
    constexpr uint32_t FUNC_NetReliable = 0x00000080;
    constexpr uint32_t FUNC_Simulated = 0x00000100;
    constexpr uint32_t FUNC_Exec = 0x00000200;
    constexpr uint32_t FUNC_Native = 0x00000400;
    constexpr uint32_t FUNC_Event = 0x00000800;
    constexpr uint32_t FUNC_Operator = 0x00001000;
    constexpr uint32_t FUNC_Static = 0x00002000;

    constexpr uint32_t CPF_Edit = 0x00000001;
    constexpr uint32_t CPF_Const = 0x00000002;
    constexpr uint32_t CPF_Input = 0x00000004;
    constexpr uint32_t CPF_ExportObject = 0x00000008;
    constexpr uint32_t CPF_OptionalParm = 0x00000010;
    constexpr uint32_t CPF_Net = 0x00000020;
    constexpr uint32_t CPF_Parm = 0x00000080;
    constexpr uint32_t CPF_OutParm = 0x00000100;
    constexpr uint32_t CPF_SkipParm = 0x00000200;
    constexpr uint32_t CPF_ReturnParm = 0x00000400;
    constexpr uint32_t CPF_CoerceParm = 0x00000800;
    constexpr uint32_t CPF_Native = 0x00001000;
    constexpr uint32_t CPF_Transient = 0x00002000;
    constexpr uint32_t CPF_Config = 0x00004000;
    constexpr uint32_t CPF_Localized = 0x00008000;
    constexpr uint32_t CPF_Travel = 0x00010000;
    constexpr uint32_t CPF_EditConst = 0x00020000;
    constexpr uint32_t CPF_GlobalConfig = 0x00040000;

    constexpr uint32_t STATE_Editable = 0x00000001;
    constexpr uint32_t STATE_Auto = 0x00000002;
    constexpr uint32_t STATE_Simulated = 0x00000004;

    constexpr uint32_t CLASS_Abstract = 0x00000001;
    constexpr uint32_t CLASS_Compiled = 0x00000002;
    constexpr uint32_t CLASS_Config = 0x00000004;
    constexpr uint32_t CLASS_Transient = 0x00000008;
    constexpr uint32_t CLASS_Parsed = 0x00000010;
    constexpr uint32_t CLASS_Localized = 0x00000020;
    constexpr uint32_t CLASS_SafeReplace = 0x00000040;
    constexpr uint32_t CLASS_RuntimeStatic = 0x00000080;
    constexpr uint32_t CLASS_NoExport = 0x00000100;
    constexpr uint32_t CLASS_NoUserCreate = 0x00000200;
    constexpr uint32_t CLASS_PerObjectConfig = 0x00000400;
    constexpr uint32_t CLASS_NativeReplication = 0x00000800;

    class UObject {
    public:
        UObject();
        virtual ~UObject();
        UObject(const UObject&) = delete;
        UObject& operator=(const UObject&) = delete;

        virtual void serialize(Reader& reader, Linker& linker);
        virtual void postLoad();

        bool isA(const UClass* other) const;
        bool isA(Name className) const;
        inline bool hasClassBit(uint32_t bit) const;
        std::string fullName() const;
        std::string pathName() const;
        UObject* outermost();

        uint8_t* propertyAddress(Name propertyName, int32_t index = 0) const;

        Name name;
        UClass* cls = nullptr;
        UObject* outer = nullptr;
        uint32_t flags = 0;
        uint32_t handle = 0;
        uint8_t* data = nullptr;
        Linker* linker = nullptr;
        int32_t exportRef = 0;
        int32_t collisionSlot = -1;
        int32_t renderLightSlot = -1;
        int32_t worldActorSlot = -1;
        bool loaded = true;
        bool destroyed = false;
        bool singular = false;
        uint8_t destroyRelationMask = 0;
        uint16_t typeBits = 0;
        bool everReferenced = false;
        std::unique_ptr<StateFrame> stateFrame;
    };

    enum : uint16_t {
        OBJ_Property = 1 << 0,
        OBJ_Function = 1 << 1,
        OBJ_State = 1 << 2,
        OBJ_Class = 1 << 3,
        OBJ_Texture = 1 << 4,
        OBJ_Mesh = 1 << 5,
        OBJ_LodMesh = 1 << 6,
        OBJ_Model = 1 << 7,
        OBJ_Window = 1 << 8,
        OBJ_TabGroupWindow = 1 << 9,
        OBJ_ModalWindow = 1 << 10,
        OBJ_RootWindow = 1 << 11,
    };

    class UField : public UObject {
    public:
        void serialize(Reader& reader, Linker& linker) override;

        UField* superField = nullptr;
        UField* next = nullptr;
    };

    class UTextBuffer : public UObject {
    public:
        void serialize(Reader& reader, Linker& linker) override;

        std::string text;
    };

    class UEnum : public UField {
    public:
        void serialize(Reader& reader, Linker& linker) override;

        std::vector<Name> names;
    };

    class UConst : public UField {
    public:
        void serialize(Reader& reader, Linker& linker) override;

        std::string value;
    };

    using NativeFunction = void (*)(UObject* self, Frame& stack, void* result);

    class UStruct : public UField {
    public:
        void serialize(Reader& reader, Linker& linker) override;

        UStruct* superStruct() const;
        UProperty* findProperty(Name propertyName) const;
        std::vector<UProperty*> fieldOrder() const;
        bool isChildOf(const UStruct* other) const;
        void initValue(uint8_t* memory) const;
        void destroyValue(uint8_t* memory) const;
        void copyValue(uint8_t* destination, const uint8_t* source) const;
        bool equalsValue(const uint8_t* a, const uint8_t* b) const;
        void link();

        UTextBuffer* scriptText = nullptr;
        UField* children = nullptr;
        Name friendlyName;
        uint32_t line = 0;
        uint32_t textPos = 0;
        std::vector<uint8_t> script;
        std::vector<UProperty*> properties;
        std::vector<UProperty*> constructed;
        size_t size = 0;
        size_t alignment = 1;
        bool linked = false;

    private:
        struct PropertySlot {
            uint32_t key = 0;
            UProperty* property = nullptr;
        };
        mutable std::vector<PropertySlot> propertyTable;
        mutable uint32_t propertyMask = 0;
        mutable size_t propertyIndexSize = 0;
        mutable UProperty* const* propertyIndexData = nullptr;
    };

    class UFunction : public UStruct {
    public:
        UFunction() { typeBits |= OBJ_Function; }
        void serialize(Reader& reader, Linker& linker) override;
        void linkFunction();

        uint16_t nativeIndex = 0;
        uint8_t precedence = 0;
        uint32_t functionFlags = 0;
        uint16_t replicationOffset = 0;
        std::vector<UProperty*> params;
        UProperty* returnParm = nullptr;
        NativeFunction native = nullptr;
        NativeFunction scriptOverride = nullptr;
        std::vector<uint8_t> stub;
        bool isNoop = false;
    };

    struct FlatFuncTable {
        struct Slot {
            uint32_t key = 0xFFFFFFFFu;
            UFunction* value = nullptr;
        };
        std::vector<Slot> slots;
        uint32_t mask = 0;

        void build(const std::unordered_map<Name, UFunction*>& map)
        {
            slots.clear();
            mask = 0;
            if (map.empty()) {
                return;
            }
            size_t cap = 8;
            while (cap < map.size() * 2) {
                cap <<= 1;
            }
            slots.assign(cap, Slot {});
            mask = static_cast<uint32_t>(cap - 1);
            for (const auto& kv : map) {
                const uint32_t key = kv.first.index();
                uint32_t idx = (key * 2654435761u) & mask;
                while (slots[idx].key != 0xFFFFFFFFu) {
                    idx = (idx + 1u) & mask;
                }
                slots[idx].key = key;
                slots[idx].value = kv.second;
            }
        }

        UFunction* find(Name functionName) const
        {
            if (slots.empty()) {
                return nullptr;
            }
            const uint32_t key = functionName.index();
            uint32_t idx = (key * 2654435761u) & mask;
            while (true) {
                const Slot& s = slots[idx];
                if (s.key == key) {
                    return s.value;
                }
                if (s.key == 0xFFFFFFFFu) {
                    return nullptr;
                }
                idx = (idx + 1u) & mask;
            }
        }
    };

    class UState : public UStruct {
    public:
        UState() { typeBits |= OBJ_State; }
        void serialize(Reader& reader, Linker& linker) override;
        void linkState();
        UFunction* findStateFunction(Name functionName) const { return functionsFlat.find(functionName); }

        uint64_t probeMask = 0;
        uint64_t ignoreMask = 0;
        uint16_t labelTableOffset = 0;
        uint32_t stateFlags = 0;
        std::unordered_map<Name, UFunction*> functions;
        FlatFuncTable functionsFlat;
        UFunction* tickFunc = nullptr;
    };

    struct ClassDependency {
        UClass* cls = nullptr;
        uint32_t deep = 0;
        uint32_t scriptTextCrc = 0;
    };

    enum : uint32_t {
        CLS_Actor = 1u << 0,
        CLS_Pawn = 1u << 1,
        CLS_ScriptedPawn = 1u << 2,
        CLS_PlayerPawn = 1u << 3,
        CLS_Mover = 1u << 4,
        CLS_Decal = 1u << 5,
        CLS_ZoneInfo = 1u << 6,
        CLS_SkyZoneInfo = 1u << 7,
        CLS_LevelInfo = 1u << 8,
        CLS_Inventory = 1u << 9,
        CLS_Animal = 1u << 10,
        CLS_FlockPawn = 1u << 11,
    };

    class UClass : public UState {
    public:
        UClass() { typeBits |= OBJ_Class; }
        ~UClass() override;
        void serialize(Reader& reader, Linker& linker) override;
        void linkClass();
        UFunction* findFunction(Name functionName) const { return vtableFlat.find(functionName); }
        UState* findState(Name stateName) const;
        UClass* superClass() const;

        uint32_t classFlags = 0;
        uint32_t classTypeBits = 0;
        uint32_t guid[4] = {};
        std::vector<ClassDependency> dependencies;
        std::vector<Name> packageImports;
        UClass* within = nullptr;
        Name configName;
        UObject* defaultObject = nullptr;
        std::unordered_map<Name, UFunction*> vtable;
        FlatFuncTable vtableFlat;
        std::unordered_map<Name, UState*> states;
        UFunction* classTickFunc = nullptr;
        std::vector<UClass*> nativeChain;
        size_t defaultsOffset = 0;
        mutable const void* scrubLayoutCache[4] = { nullptr, nullptr, nullptr, nullptr };
    };

    inline bool UObject::hasClassBit(uint32_t bit) const
    {
        return cls && (cls->classTypeBits & bit) != 0;
    }

    enum class PropType : uint8_t {
        Byte,
        Int,
        Bool,
        Float,
        Object,
        Class,
        Name,
        Str,
        String,
        Struct,
        Array,
        Map,
        FixedArray,
        Pointer,
    };

    class UProperty : public UField {
    public:
        explicit UProperty(PropType propertyType);
        void serialize(Reader& reader, Linker& linker) override;

        size_t elementSize() const;
        size_t elementAlignment() const;
        size_t totalSize() const;
        bool needsConstruct() const;
        void construct(uint8_t* memory) const;
        void destroy(uint8_t* memory) const;
        void copy(uint8_t* destination, const uint8_t* source) const;
        bool equals(const uint8_t* a, const uint8_t* b) const;
        void constructAll(uint8_t* memory) const;
        void destroyAll(uint8_t* memory) const;
        void copyAll(uint8_t* destination, const uint8_t* source) const;
        std::string toText(const uint8_t* memory) const;
        bool fromText(uint8_t* memory, std::string_view text) const;
        void clear(uint8_t* memory) const;

        PropType type;
        bool isDestroyRelation = false;
        int32_t arrayDim = 1;
        uint32_t propertyFlags = 0;
        Name category;
        uint16_t replicationOffset = 0;
        size_t offset = 0;
        UEnum* enumType = nullptr;
        UClass* objectClass = nullptr;
        UClass* metaClass = nullptr;
        UStruct* structType = nullptr;
        UProperty* inner = nullptr;
        UProperty* mapValue = nullptr;
        int32_t fixedCount = 0;
    };

    template <typename T>
    T* cast(UObject* object)
    {
        return dynamic_cast<T*>(object);
    }

    template <typename T>
    const T* cast(const UObject* object)
    {
        return dynamic_cast<const T*>(object);
    }

    template <>
    inline UProperty* cast<UProperty>(UObject* object)
    {
        return (object && (object->typeBits & OBJ_Property)) ? static_cast<UProperty*>(object) : nullptr;
    }

    template <>
    inline const UProperty* cast<UProperty>(const UObject* object)
    {
        return (object && (object->typeBits & OBJ_Property)) ? static_cast<const UProperty*>(object) : nullptr;
    }

    template <>
    inline UFunction* cast<UFunction>(UObject* object)
    {
        return (object && (object->typeBits & OBJ_Function)) ? static_cast<UFunction*>(object) : nullptr;
    }

    template <>
    inline const UFunction* cast<UFunction>(const UObject* object)
    {
        return (object && (object->typeBits & OBJ_Function)) ? static_cast<const UFunction*>(object) : nullptr;
    }

    template <>
    inline UState* cast<UState>(UObject* object)
    {
        return (object && (object->typeBits & OBJ_State)) ? static_cast<UState*>(object) : nullptr;
    }

    template <>
    inline const UState* cast<UState>(const UObject* object)
    {
        return (object && (object->typeBits & OBJ_State)) ? static_cast<const UState*>(object) : nullptr;
    }

    template <>
    inline UClass* cast<UClass>(UObject* object)
    {
        return (object && (object->typeBits & OBJ_Class)) ? static_cast<UClass*>(object) : nullptr;
    }

    template <>
    inline const UClass* cast<UClass>(const UObject* object)
    {
        return (object && (object->typeBits & OBJ_Class)) ? static_cast<const UClass*>(object) : nullptr;
    }
}
