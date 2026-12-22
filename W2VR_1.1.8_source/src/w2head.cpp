// Player head position and first-person visibility for the GOG 3.5.0.26g build.
#include <windows.h>
#include <cstdint>
#include <cmath>
#include <cstring>
#include "MinHook.h"
#include "log.h"
#include "w2vr.h"

namespace {
template <typename T>
bool Read(uintptr_t address, T& out) {
    return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                                       &out, sizeof out, nullptr);
}

uintptr_t GogBase() {
    const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.TimeDateStamp != 0x644689F9) return 0;
    const auto* section = IMAGE_FIRST_SECTION(nt);
    return section->Misc.VirtualSize == 0x008FC18D ? base : 0;
}

uintptr_t Geralt(uintptr_t base) {
    uintptr_t game, player, table;
    if (!Read(base + 0x1075740, game) || !game ||
        !Read(game + 0x250, player) || !player ||
        !Read(player, table) || table != base + 0x94ADCC) return 0;
    return player;
}

volatile LONG g_hidePlayer = 0;
PVOID volatile g_hiddenAvatar = nullptr;
volatile LONG g_gameWantsHidden = 0;

using HideFn = void (__attribute__((thiscall)) *)(void*, unsigned, unsigned);
HideFn g_setHidden = nullptr;

void __attribute__((fastcall)) KeepFirstPersonAvatarHidden(void* actor, void*, unsigned hide, unsigned mode) {
    if (actor == InterlockedCompareExchangePointer(&g_hiddenAvatar, nullptr, nullptr)) {
        InterlockedExchange(&g_gameWantsHidden, (hide & 0xff) != 0);
        if (!(hide & 0xff)) return;
    }
    g_setHidden(actor, hide, mode);
}

bool IsHead(uintptr_t nameRecord) {
    uintptr_t name;
    char text[5];
    return Read(nameRecord, name) && Read(name, text) &&
           text[0] == 'h' && text[1] == 'e' && text[2] == 'a' && text[3] == 'd' && !text[4];
}

bool ReadComponentHead(uintptr_t base, uintptr_t animated, const float root[3], float head[3]) {
    uintptr_t table;
    if (!Read(animated, table)) return false;
    const bool skeletal = table == base + 0xB6756C;
    if (!skeletal && table != base + 0x94C34C &&
        table != base + 0xB2D35C && table != base + 0xB31E94) return false;

    // The animation interface at +0xe0 exposes two pose-buffer layouts.
    const uintptr_t skeleton = animated + 0xe0;
    uintptr_t resources, names, nameEntries, matrices;
    uint32_t nameCount, matrixCount;
    if (!Read(skeleton + (skeletal ? 0x08 : 0x1c), resources) || !resources ||
        !Read(resources + 0x5c, names) || !names ||
        !Read(names + 0x0c, nameEntries) || !nameEntries ||
        !Read(names + 0x10, nameCount) || !nameCount || nameCount > 512 ||
        !Read(skeleton + (skeletal ? 0x14 : 0x80), matrixCount) || !matrixCount || matrixCount > 512 ||
        !Read(skeleton + (skeletal ? 0x10 : 0x8c), matrices) || !matrices) return false;

    static uintptr_t cachedNames = 0;
    static uint32_t cachedIndex = 0;
    const uint32_t count = nameCount < matrixCount ? nameCount : matrixCount;
    auto headAt = [&](uint32_t index) {
        uintptr_t nameRecord;
        return index < count && Read(nameEntries + index * sizeof(uintptr_t), nameRecord) && IsHead(nameRecord);
    };
    uint32_t index = cachedIndex;
    if (cachedNames != nameEntries || !headAt(index)) {
        index = 0;
        while (index < count && !headAt(index)) ++index;
        if (index == count) return false;
        cachedNames = nameEntries;
        cachedIndex = index;
    }

    float matrix[16];
    if (!Read(matrices + index * sizeof matrix, matrix) || !std::isfinite(matrix[15]) ||
        std::abs(matrix[15] - 1.f) > 0.05f) return false;
    const float dx = matrix[12] - root[0], dy = matrix[13] - root[1], dz = matrix[14] - root[2];
    if (!(dx * dx + dy * dy < 0.65f * 0.65f && dz > 1.15f && dz < 2.15f)) return false;
    std::memcpy(head, matrix + 12, 3 * sizeof(float));
    return true;
}
}

bool W2ReadPlayerEyeAnchor(float position[3], bool& inCombat, const char*& status) {
    static const uintptr_t base = GogBase();
    inCombat = false;
    status = "unsupported executable";
    if (!base) return false;

    const uintptr_t player = Geralt(base);
    status = "Geralt or his world position is unavailable";
    float root[3];
    // The stock GetWorldPosition wrapper reads the actor's world-matrix translation.
    if (!player || !Read(player + 0xa0, root)) return false;
    for (float coord : root) if (!std::isfinite(coord)) return false;

    int32_t combat;
    inCombat = Read(player + 0x6bc, combat) && combat > 0; // stock IsInCombat
    static constexpr float defaultHeadHeight = 1.65f;
    const auto now = GetTickCount64();
    static uintptr_t lastPlayer = 0;
    static ULONGLONG lastSample = 0;
    static ULONGLONG nextHeadProbe = 0;
    static float headHeight = defaultHeadHeight;
    if (player != lastPlayer || now - lastSample > 2000) {
        lastPlayer = player;
        headHeight = defaultHeadHeight;
        nextHeadProbe = 0;
    }
    lastSample = now;

    // Keep the pre-combat head height over the moving actor during attack animations.
    if (!inCombat && now >= nextHeadProbe) {
        uintptr_t animated = 0;
        Read(player + 0x184, animated);
        bool headFound = ReadComponentHead(base, animated, root, position);
        if (!headFound) {
            uintptr_t components;
            uint32_t count;
            if (Read(player + 0xc4, components) && components &&
                Read(player + 0xc8, count) && count <= 128) {
                for (uint32_t i = 0; i < count; ++i) {
                    uintptr_t component;
                    if (Read(components + i * sizeof(uintptr_t), component) && component != animated &&
                        ReadComponentHead(base, component, root, position)) {
                        headFound = true;
                        break;
                    }
                }
            }
        }
        if (headFound) {
            headHeight = position[2] - root[2];
            status = "active (head bone)";
            return true;
        }
        nextHeadProbe = now + 250;
    }

    std::memcpy(position, root, sizeof root);
    position[2] += headHeight;
    status = inCombat ? "active (combat body root)" : "active (body root, head pose unavailable)";
    return true;
}

void W2SetFirstPersonBodyHidden(bool hide) {
    InterlockedExchange(&g_hidePlayer, hide);
}

void W2UpdateFirstPersonBodyVisibility() {
    const bool enabled = InterlockedCompareExchange(&g_hidePlayer, 0, 0) != 0;
    const auto owned = InterlockedCompareExchangePointer(&g_hiddenAvatar, nullptr, nullptr);
    if (!enabled && !owned) return;
    const bool wantHidden = enabled && g_vr.active && g_vr.mode != VRMODE_SCREEN &&
                            W2CamActive() && W2CamFirstPerson() && !W2GameMenuOpen();
    if (!wantHidden && !owned) return;

    static const uintptr_t base = GogBase();
    static const bool visibilityReady = [] {
        if (!base) return false;
        const uintptr_t address = base + 0x6DA693;
        constexpr unsigned char expected[]{0x55, 0x8b, 0xec, 0x53, 0x56, 0x8b, 0xf1};
        unsigned char actual[sizeof expected];
        if (!Read(address, actual) || memcmp(actual, expected, sizeof expected)) return false;

        // Both CPlayer::SetHideInGame and CActor::SetVisibility use this setter.
        auto* target = reinterpret_cast<void*>(address);
        void* original = nullptr;
        g_setHidden = reinterpret_cast<HideFn>(target);
        if (MH_CreateHook(target, reinterpret_cast<void*>(&KeepFirstPersonAvatarHidden), &original) == MH_OK) {
            g_setHidden = reinterpret_cast<HideFn>(original);
            if (MH_EnableHook(target) == MH_OK) {
                LOGI("camera: installed first-person visibility override");
                return true;
            }
            MH_RemoveHook(target);
            g_setHidden = reinterpret_cast<HideFn>(target);
        }
        LOGW("camera: first-person visibility override unavailable; reapplying the hide flag on game ticks");
        return true;
    }();
    if (!visibilityReady) return;

    auto* actor = reinterpret_cast<void*>(Geralt(base));
    if (actor != owned) InterlockedExchangePointer(&g_hiddenAvatar, nullptr);
    if (!actor) return;

    uint16_t flags;
    if (!Read(reinterpret_cast<uintptr_t>(actor) + 0x50, flags)) return;
    constexpr uint16_t hiddenInGame = 0x0100;
    if (wantHidden) {
        if (actor != owned) {
            InterlockedExchange(&g_gameWantsHidden, (flags & hiddenInGame) != 0);
            InterlockedExchangePointer(&g_hiddenAvatar, actor);
            LOGI("camera: hiding Geralt for first person");
        }
        if (!(flags & hiddenInGame)) g_setHidden(actor, 1, 0);
    } else if (actor == owned) {
        InterlockedExchangePointer(&g_hiddenAvatar, nullptr);
        const bool nativeHidden = InterlockedCompareExchange(&g_gameWantsHidden, 0, 0) != 0;
        if (((flags & hiddenInGame) != 0) != nativeHidden) g_setHidden(actor, nativeHidden, 0);
        LOGI("camera: returned Geralt visibility to the game");
    }
}
