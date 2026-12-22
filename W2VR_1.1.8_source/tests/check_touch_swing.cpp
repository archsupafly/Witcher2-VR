#include "../third_party/xrbridge/src/host/swing.h"
#include <cstdio>
#include <initializer_list>

static bool Check(int refresh) {
    SwingDetector detector;
    int64_t time = 1000000000;
    const int64_t frame = 1000000000 / refresh;
    float position = 0;
    auto move = [&](float speed, float seconds) {
        int attacks = 0;
        const int frames = int(seconds * refresh);
        for (int i = 0; i < frames; ++i) {
            time += frame;
            position += speed * (float(frame) * 1e-9f);
            attacks += detector.Sample(time, position, 0, 0);
        }
        return attacks;
    };
    if (move(0.4f, 0.2f) != 0 || move(2.5f, 0.45f) != 1) return false;
    if (move(0, 0.12f) != 0 || move(-2.5f, 0.15f) != 1) return false;
    detector.Reset();
    if (move(2.5f, 0.35f) != 0 || move(0, 0.1f) != 0) return false;
    position += 0.7f;
    if (move(0, 0.1f) != 0 || move(2.5f, 0.025f) != 0) return false;
    time += 100000000;
    return move(2.5f, 0.15f) == 0;
}

int main() {
    for (int refresh : { 72, 80, 90, 120 }) {
        if (!Check(refresh)) {
            std::printf("FAIL: swing detection at %d Hz\n", refresh);
            return 1;
        }
    }
    std::puts("Touch swing checks passed at 72, 80, 90 and 120 Hz");
}
