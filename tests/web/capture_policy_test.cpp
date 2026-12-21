#include "../../examples/web_capture.hpp"

#include <cassert>

int main() {
    using fuhglgraphics::examples::WebCapture;
    const WebCapture continuous;
    const WebCapture capture(true);
    int completed = 0, captureFrames = 0;
    for (int tick = 0; tick < 100; ++tick) {
        assert(continuous.shouldRender(tick));
        assert(!continuous.isCaptureFrame(tick));
        if (capture.shouldRender(completed)) {
            ++completed;
            if (capture.isCaptureFrame(completed)) ++captureFrames;
        }
    }
    assert(completed == WebCapture::frameNumber);
    assert(captureFrames == 1);
    assert(!capture.shouldRender(completed));
    return 0;
}
