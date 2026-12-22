#pragma once
#include <windows.h>
#include <xinput.h>
#include <openxr/openxr.h>
#include <algorithm>
#include <cstring>
#include "xrbridge/ipc.h"
#include "log.h"
#include "swing.h"

class TouchInput {
    enum Control { LX, LY, RX, RY, LT, RT, LG, RG, LClick, RClick, A, B, X, Y, GripPose, LeftGripPose, Menu, Count };
    XrActionSet set_ = XR_NULL_HANDLE;
    XrAction actions_[Count]{};
    bool attached_ = false;
    bool wasActive_ = false;
    XrSpace gripSpace_ = XR_NULL_HANDLE, leftGripSpace_ = XR_NULL_HANDLE;
    SwingDetector detector_;
    xrb::IpcSwing swing_{};
    bool eventValid_ = false;

    static bool Check(XrResult result, const char* operation) {
        if (XR_SUCCEEDED(result)) return true;
        LOGW("Touch input: %s failed (%d)", operation, int(result));
        return false;
    }

public:
    void Init(XrInstance instance, XrSession session, bool touchPlus) {
        XrActionSetCreateInfo setInfo{XR_TYPE_ACTION_SET_CREATE_INFO};
        strcpy_s(setInfo.actionSetName, "gamepad");
        strcpy_s(setInfo.localizedActionSetName, "Gamepad");
        if (!Check(xrCreateActionSet(instance, &setInfo, &set_), "create action set")) return;

        static constexpr const char* names[] = {
            "left_x", "left_y", "right_x", "right_y", "left_trigger", "right_trigger",
            "left_grip", "right_grip", "left_stick_click", "right_stick_click",
            "a_button", "b_button", "x_button", "y_button", "right_grip_pose", "left_grip_pose", "left_menu"
        };
        static constexpr const char* paths[] = {
            "/user/hand/left/input/thumbstick/x", "/user/hand/left/input/thumbstick/y",
            "/user/hand/right/input/thumbstick/x", "/user/hand/right/input/thumbstick/y",
            "/user/hand/left/input/trigger/value", "/user/hand/right/input/trigger/value",
            "/user/hand/left/input/squeeze/value", "/user/hand/right/input/squeeze/value",
            "/user/hand/left/input/thumbstick/click", "/user/hand/right/input/thumbstick/click",
            "/user/hand/right/input/a/click", "/user/hand/right/input/b/click",
            "/user/hand/left/input/x/click", "/user/hand/left/input/y/click",
            "/user/hand/right/input/grip/pose", "/user/hand/left/input/grip/pose", "/user/hand/left/input/menu/click"
        };
        XrActionSuggestedBinding bindings[Count]{};
        for (int i = 0; i < Count; ++i) {
            XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
            info.actionType = (i == GripPose || i == LeftGripPose) ? XR_ACTION_TYPE_POSE_INPUT :
                              i < LClick ? XR_ACTION_TYPE_FLOAT_INPUT : XR_ACTION_TYPE_BOOLEAN_INPUT;
            strcpy_s(info.actionName, names[i]);
            strcpy_s(info.localizedActionName, names[i]);
            if (!Check(xrCreateAction(set_, &info, &actions_[i]), names[i])) return;
            bindings[i].action = actions_[i];
            if (!Check(xrStringToPath(instance, paths[i], &bindings[i].binding), paths[i])) return;
        }

        auto suggest = [&](const char* profile) {
            XrInteractionProfileSuggestedBinding info{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
            if (!Check(xrStringToPath(instance, profile, &info.interactionProfile), profile)) return false;
            info.countSuggestedBindings = Count;
            info.suggestedBindings = bindings;
            XrResult result = xrSuggestInteractionProfileBindings(instance, &info);
            if (result == XR_ERROR_PATH_UNSUPPORTED) {
                LOGW("Touch input: retrying %s without left Menu", profile);
                info.countSuggestedBindings = Menu;   // Menu is the last binding
                result = xrSuggestInteractionProfileBindings(instance, &info);
            }
            return Check(result, profile);
        };
        const bool touch = suggest("/interaction_profiles/oculus/touch_controller");
        const bool plus = touchPlus && suggest("/interaction_profiles/meta/touch_controller_plus");
        if (!touch && !plus) return;

        XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
        attach.countActionSets = 1;
        attach.actionSets = &set_;
        attached_ = Check(xrAttachSessionActionSets(session, &attach), "attach action set");
        if (!attached_) return;
        XrActionSpaceCreateInfo space{XR_TYPE_ACTION_SPACE_CREATE_INFO};
        space.action = actions_[GripPose];
        space.poseInActionSpace.orientation.w = 1;
        Check(xrCreateActionSpace(session, &space, &gripSpace_), "create right grip space");
        space.action = actions_[LeftGripPose];
        Check(xrCreateActionSpace(session, &space, &leftGripSpace_), "create left grip space");
    }

    void Publish(XrSession session, bool focused, xrb::IpcShared& shared,
                 XrSpace base = XR_NULL_HANDLE, XrTime time = 0, xrb::IpcPose (*recenterGrip)(const xrb::IpcPose&) = nullptr) {
        xrb::IpcGamepad pad{};
        xrb::IpcGripPose grip{}, leftGrip{};
        bool armed = false;
        const bool swingEnabled = shared.swingEnabled != 0;
        const bool active = attached_ && focused && Read(session, swingEnabled, pad, armed);
        if (active && base) {
            grip = LocateGrip(session, base, time, GripPose, gripSpace_);
            leftGrip = LocateGrip(session, base, time, LeftGripPose, leftGripSpace_);
        }
        if (!swingEnabled || !armed || !grip.tracked) {
            detector_.Reset();
            eventValid_ = false;
        } else if (detector_.Sample(time, grip.pose.px, grip.pose.py, grip.pose.pz)) {
            if (++swing_.serial == 0) ++swing_.serial;
            swing_.tick = uint32_t(GetTickCount64());
            eventValid_ = true;
            LOGI("Touch swing: detected #%u", swing_.serial);
        }
        if (active != wasActive_) {
            LOGI("Touch input: %s", active ? "active" : "inactive");
            wasActive_ = active;
        }
        ++shared.padSeq;
        MemoryBarrier();
        shared.pad = pad;
        shared.swing = eventValid_ ? swing_ : xrb::IpcSwing{};
        if (recenterGrip && grip.tracked) grip.pose = recenterGrip(grip.pose);
        if (recenterGrip && leftGrip.tracked) leftGrip.pose = recenterGrip(leftGrip.pose);
        shared.rightGrip = grip;
        shared.leftGrip = leftGrip;
        shared.gripArmed = armed;
        shared.padActive = active;
        shared.padTick = uint32_t(GetTickCount64());
        MemoryBarrier();
        ++shared.padSeq;
    }

private:
    xrb::IpcGripPose LocateGrip(XrSession session, XrSpace base, XrTime time, Control control, XrSpace space) const {
        XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
        get.action = actions_[control];
        XrActionStatePose pose{XR_TYPE_ACTION_STATE_POSE};
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        constexpr XrSpaceLocationFlags required = XR_SPACE_LOCATION_POSITION_TRACKED_BIT |
            XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT |
            XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        if (!space || xrGetActionStatePose(session, &get, &pose) != XR_SUCCESS || !pose.isActive ||
            xrLocateSpace(space, base, time, &loc) != XR_SUCCESS ||
            (loc.locationFlags & required) != required) return {};
        const auto& p = loc.pose.position;
        const auto& q = loc.pose.orientation;
        return {{p.x, p.y, p.z, q.x, q.y, q.z, q.w}, 1, time};
    }

    bool Read(XrSession session, bool swingEnabled, xrb::IpcGamepad& pad, bool& armed) {
        XrActiveActionSet activeSet{set_, XR_NULL_PATH};
        XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
        sync.countActiveActionSets = 1;
        sync.activeActionSets = &activeSet;
        if (xrSyncActions(session, &sync) != XR_SUCCESS) return false;

        float values[Count]{};
        bool active = false;
        for (int i = 0; i < Count; ++i) {
            if (i == GripPose || i == LeftGripPose) continue;
            XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
            info.action = actions_[i];
            if (i < LClick) {
                XrActionStateFloat state{XR_TYPE_ACTION_STATE_FLOAT};
                if (xrGetActionStateFloat(session, &info, &state) == XR_SUCCESS && state.isActive) {
                    active = true;
                    values[i] = state.currentState;
                }
            } else {
                XrActionStateBoolean state{XR_TYPE_ACTION_STATE_BOOLEAN};
                if (xrGetActionStateBoolean(session, &info, &state) == XR_SUCCESS && state.isActive) {
                    active = true;
                    values[i] = float(state.currentState);
                }
            }
        }

        auto axis = [](float value) {
            return int16_t(std::clamp(value, -1.0f, 1.0f) * (value < 0 ? 32768 : 32767));
        };
        auto trigger = [](float value) {
            return uint8_t(std::clamp(value, 0.0f, 1.0f) * 255);
        };
        const bool shift = values[LG] > 0.55f;
        const bool rightGrip = values[RG] > 0.55f;
        armed = rightGrip;
        pad.leftX = shift ? 0 : axis(values[LX]);
        pad.leftY = shift ? 0 : axis(values[LY]);
        pad.rightX = axis(values[RX]);
        pad.rightY = axis(values[RY]);
        pad.leftTrigger = trigger(values[LT]);
        pad.rightTrigger = trigger(values[RT]);
        if (values[A]) pad.buttons |= shift ? XINPUT_GAMEPAD_START : XINPUT_GAMEPAD_A;
        if (values[B]) pad.buttons |= shift ? XINPUT_GAMEPAD_BACK : XINPUT_GAMEPAD_B;
        if (values[X]) pad.buttons |= shift ? XINPUT_GAMEPAD_LEFT_SHOULDER : XINPUT_GAMEPAD_X;
        if (values[Y]) pad.buttons |= shift ? XINPUT_GAMEPAD_RIGHT_SHOULDER : XINPUT_GAMEPAD_Y;
        if (values[Menu]) pad.buttons |= XINPUT_GAMEPAD_START;
        if (values[LClick]) pad.buttons |= XINPUT_GAMEPAD_LEFT_THUMB;
        if (values[RClick]) pad.buttons |= XINPUT_GAMEPAD_RIGHT_THUMB;
        if (rightGrip && !swingEnabled) pad.buttons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
        if (shift) {
            if (values[LX] < -0.65f) pad.buttons |= XINPUT_GAMEPAD_DPAD_LEFT;
            if (values[LX] > 0.65f) pad.buttons |= XINPUT_GAMEPAD_DPAD_RIGHT;
            if (values[LY] < -0.65f) pad.buttons |= XINPUT_GAMEPAD_DPAD_DOWN;
            if (values[LY] > 0.65f) pad.buttons |= XINPUT_GAMEPAD_DPAD_UP;
        }
        return active;
    }
};
