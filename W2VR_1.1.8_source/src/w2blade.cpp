#include <windows.h>
#include <atomic>
#include <cwchar>
#include <cstring>
#include "MinHook.h"
#include "vrkit_input.h"
#include "xrbridge/client.h"
#include "log.h"
#include "w2vr.h"
#include "w2blade.h"

namespace {
using namespace w2blade;
using ReadFn = bool (__attribute__((thiscall)) *)(void*,const wchar_t*,const wchar_t* const*,const wchar_t* const*,float*);
using WriteFn = bool (__attribute__((thiscall)) *)(void*,const wchar_t*,const wchar_t*,const wchar_t*,const float*);
ReadFn readConfig = nullptr;
WriteFn writeConfig = nullptr;
std::atomic<bool> enabled{false}, gameplay{false};
std::atomic<uint32_t> lastDrawUpdate{0};
std::atomic<int> drawn{-1};
std::atomic<uint32_t> gloves{1};

SRWLOCK trackLock = SRWLOCK_INIT;
struct Sample { Blade blade; uint32_t tick; };
Sample history[24]{};
unsigned sampleCount = 0;
int64_t lastPoseTime = 0;
uint32_t stroke = 0, spentStroke = 0, strokeTick = 0;
Vec candidate{};
bool pendingContact = false;   // Written and consumed by the WitcherScript timer.

bool IsChannel(const wchar_t* category,const wchar_t* section,const wchar_t* key) {
    return category && !wcscmp(category,L"W2VR") && section && !wcscmp(section,L"Blade") && key;
}

void ResetPath() {
    AcquireSRWLockExclusive(&trackLock);
    sampleCount = 0;
    lastPoseTime = 0;
    stroke = 0;
    ReleaseSRWLockExclusive(&trackLock);
}

bool HasStroke(uint32_t now) {
    return gameplay.load() && drawn.load() > 0 && stroke && stroke != spentStroke &&
           now-strokeTick <= 230 && xrb::ClientSwordRendered(drawn.load());
}

bool __attribute__((fastcall)) ReadBlade(void* manager,void*,const wchar_t* category,
                                      const wchar_t* const* section,const wchar_t* const* key,float* value) {
    // The GOG reader takes two engine string references. The writer takes raw strings.
    if (!IsChannel(category,section ? *section : nullptr,key ? *key : nullptr)) return readConfig(manager,category,section,key,value);
    if (!value) return false;
    *value = 0;
    const auto now = uint32_t(GetTickCount64());
    if (!wcscmp(*key,L"Active")) { *value = gameplay.load() ? 1.f : 0.f; return true; }
    AcquireSRWLockExclusive(&trackLock);
    if (!wcscmp(*key,L"Swing")) {
        pendingContact = false;
        *value = HasStroke(now) && sampleCount ? 1.f : 0.f;
    } else if (!wcscmp(*key,L"Contact")) {
        *value = -1.f;
        if (HasStroke(now) && Valid(candidate)) {
            constexpr float radius = 0.27f;
            float best = radius*radius;
            for (unsigned i=0;i<sampleCount;++i) {
                if (now-history[i].tick > 240 || int32_t(history[i].tick-strokeTick) < -65) continue;
                const Blade end = history[i].blade;
                const bool adjacent = i && history[i].tick-history[i-1].tick <= 85 &&
                    int32_t(history[i-1].tick-strokeTick) >= -90;
                const float distance = adjacent ? SweepDistanceSquared(history[i-1].blade,end,candidate)
                                                : DistanceSquared(end,candidate);
                if (distance < best) { best = distance; *value = distance; }
            }
            pendingContact |= *value >= 0.f;
        }
    } else if (!wcscmp(*key,L"Commit") && pendingContact && HasStroke(now)) {
        spentStroke = stroke;
        pendingContact = false;
        *value = 1.f;
        LOGI("tracked blade: contact accepted for stroke %u",stroke);
    }
    ReleaseSRWLockExclusive(&trackLock);
    return true;
}

bool __attribute__((fastcall)) WriteBlade(void* manager,void*,const wchar_t* category,
                                       const wchar_t* section,const wchar_t* key,const float* value) {
    if (!IsChannel(category,section,key)) return writeConfig(manager,category,section,key,value);
    if (!value) return false;
    if (!wcscmp(key,L"Drawn")) {
        const int state = *value >= 0.f && *value <= 256.f ? int(*value) : 0;
        lastDrawUpdate.store(uint32_t(GetTickCount64()));
        const int prior = drawn.exchange(state);
        if (prior != state) {
            ResetPath();
            LOGI("tracked blade: equipped visual %d (0 means empty or unsupported)",state);
        }
    } else if (!wcscmp(key,L"Gloves")) {
        gloves.store(*value >= 1.f && *value <= 256.f ? uint32_t(*value) : 1u);
    } else if (!wcscmp(key,L"TargetX")) candidate.x = *value;
    else if (!wcscmp(key,L"TargetY")) candidate.y = *value;
    else if (!wcscmp(key,L"TargetZ")) candidate.z = *value;
    return true;
}

bool InstallChannel() {
    const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base+dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.TimeDateStamp != 0x644689F9 ||
        IMAGE_FIRST_SECTION(nt)->Misc.VirtualSize != 0x008FC18D) return false;
    auto* reader = reinterpret_cast<void*>(base+0x1E916);
    auto* writer = reinterpret_cast<void*>(base+0x20D54);
    const unsigned char readBytes[]{0x55,0x8b,0xec,0x83,0xec,0x10,0x53,0x56};
    const unsigned char writeBytes[]{0x55,0x8b,0xec,0x83,0xe4,0xf8,0x83,0xec,0x34};
    if (memcmp(reader,readBytes,sizeof readBytes) || memcmp(writer,writeBytes,sizeof writeBytes)) return false;
    void* readOriginal = nullptr;
    void* writeOriginal = nullptr;
    if (MH_CreateHook(reader,reinterpret_cast<void*>(&ReadBlade),&readOriginal) != MH_OK) return false;
    if (MH_CreateHook(writer,reinterpret_cast<void*>(&WriteBlade),&writeOriginal) != MH_OK) {
        MH_RemoveHook(reader);
        return false;
    }
    readConfig = reinterpret_cast<ReadFn>(readOriginal);
    writeConfig = reinterpret_cast<WriteFn>(writeOriginal);
    if (MH_EnableHook(writer) == MH_OK && MH_EnableHook(reader) == MH_OK) return true;
    MH_RemoveHook(reader);
    MH_RemoveHook(writer);
    return false;
}
} // namespace

void W2SetSwingTest(bool on) { enabled.store(on); }

void W2UpdateTrackedSword() {
    if (!enabled.load() && !gameplay.load()) return;
    static const bool installed = [] {
        const bool ok = InstallChannel();
        if (ok) LOGI("tracked blade: ready for the GOG weapon script");
        else LOGW("tracked blade: GOG script channel unavailable");
        return ok;
    }();
    const bool active = installed && enabled.load() && g_vr.active && g_vr.mode != VRMODE_SCREEN &&
                        W2CamActive() && W2CamFirstPerson() && !W2GamePaused(nullptr) &&
                        !vrkit::input::IsBlockingGame();
    if (gameplay.exchange(active) && !active) ResetPath();
    if (!active || uint32_t(GetTickCount64())-lastDrawUpdate.load()>300) {
        if (drawn.exchange(-1) >= 0) ResetPath();
    }
    const uint32_t sword = active && drawn.load() > 0 ? uint32_t(drawn.load()) : 0;
    xrb::ClientShowEquipment(active ? gloves.load() : 0, sword);
    xrb::ClientAllowSwing(sword != 0);
}

void W2SampleTrackedBlade(const float eyeWorld[3],const float basis[3][3],
                          const xrb::IpcPose& eye,float scale) {
    const int sword = drawn.load();
    if (!gameplay.load() || sword <= 0) return;
    float start, end;
    if (!xrb::ClientSwordRendered(sword, &start, &end)) { ResetPath(); return; }
    xrb::IpcGamepad pad{};
    xrb::IpcSwing swing{};
    xrb::IpcGripPose grip{};
    bool armed = false;
    if (!xrb::ClientReadGamepad(pad,&swing,&grip,&armed) || !grip.tracked || !armed) {
        ResetPath();
        return;
    }
    const auto now = uint32_t(GetTickCount64());
    const auto blade = ToWorld(eyeWorld,basis,eye,grip.pose,scale,start,end);
    if (!Valid(blade.start) || !Valid(blade.end)) { ResetPath(); return; }
    AcquireSRWLockExclusive(&trackLock);
    if (grip.time != lastPoseTime) {
        if (sampleCount) {
            const Vec shift = blade.start-history[sampleCount-1].blade.start;
            if (now-history[sampleCount-1].tick>85 || Dot(shift,shift)>0.7f*0.7f || grip.time<lastPoseTime)
                sampleCount = 0;
        }
        if (sampleCount == std::size(history)) {
            memmove(history,history+1,sizeof(history)-sizeof(history[0]));
            --sampleCount;
        }
        history[sampleCount++] = {blade,now};
        lastPoseTime = grip.time;
    }
    if (swing.serial && now-swing.tick <= 230) { stroke = swing.serial; strokeTick = swing.tick; }
    else stroke = 0;
    ReleaseSRWLockExclusive(&trackLock);
}
