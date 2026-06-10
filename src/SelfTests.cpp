#include "SelfTests.h"

#include "GestureEngine.h"
#include "Json.h"
#include "Logger.h"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace edge {
namespace {

class FakeSink final : public IGestureSink {
public:
    void BeginSuppression() override { events.push_back("suppress-begin"); }
    void ConfirmSuppression() override { events.push_back("suppress-confirm"); }
    void CancelSuppression() override { events.push_back("suppress-cancel"); }
    void DiscardSuppression() override { events.push_back("suppress-discard"); }
    void EndSuppression() override { events.push_back("suppress-end"); }
    void BeginEdgeAction(ActionType action) override {
        events.push_back(std::string("edge-begin:") + ToString(action));
    }
    void AdjustEdgeAction(ActionType action, double amount) override {
        events.push_back(std::string("edge-adjust:") + ToString(action));
        adjustments.push_back(amount);
    }
    void EndEdgeAction(ActionType action) override {
        events.push_back(std::string("edge-end:") + ToString(action));
    }
    void TriggerAction(ActionType action) override {
        events.push_back(std::string("trigger:") + ToString(action));
    }
    void BeginDrag() override { events.push_back("drag-begin"); }
    void MoveDrag(double x, double y) override {
        events.push_back("drag-move");
        dragX += x;
        dragY += y;
    }
    void EndDrag() override { events.push_back("drag-end"); }

    std::size_t Count(const std::string& value) const {
        std::size_t result = 0;
        for (const auto& event : events) {
            if (event == value) ++result;
        }
        return result;
    }

    std::vector<std::string> events;
    std::vector<double> adjustments;
    double dragX = 0;
    double dragY = 0;
};

TouchFrame Frame(std::uint64_t time, std::initializer_list<TouchContact> contacts) {
    TouchFrame frame;
    frame.deviceId = 1;
    frame.timestampMs = time;
    frame.contacts = contacts;
    frame.reportedContactCount = static_cast<std::uint32_t>(frame.contacts.size());
    return frame;
}

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void TestShortEdgeReplays() {
    FakeSink sink;
    GestureEngine engine(Config{}, sink);
    engine.OnFrame(Frame(0, {{1, 0.02, 0.5, true}}));
    engine.OnFrame(Frame(20, {{1, 0.02, 0.51, true}}));
    engine.OnFrame(Frame(30, {}));
    Require(sink.Count("suppress-begin") == 1, "edge candidate did not suppress");
    Require(sink.Count("suppress-cancel") == 1, "short edge did not replay");
    Require(sink.adjustments.empty(), "short edge adjusted an action");
}

void TestEdgeActivation() {
    FakeSink sink;
    GestureEngine engine(Config{}, sink);
    engine.OnFrame(Frame(0, {{1, 0.02, 0.6, true}}));
    engine.OnFrame(Frame(20, {{1, 0.02, 0.55, true}}));
    engine.OnFrame(Frame(40, {{1, 0.02, 0.50, true}}));
    engine.OnFrame(Frame(50, {}));
    Require(sink.Count("suppress-confirm") == 1, "edge was not confirmed");
    Require(sink.Count("edge-begin:brightness") == 1, "brightness did not begin");
    Require(sink.adjustments.size() == 2, "edge deltas were not emitted");
    Require(sink.adjustments.front() > 0, "upward edge motion should increase brightness");
    Require(sink.Count("edge-end:brightness") == 1, "brightness did not end");
}

void TestEdgeIntentThreshold() {
    FakeSink leftSink;
    GestureEngine leftEngine(Config{}, leftSink);
    leftEngine.OnFrame(Frame(0, {{1, 0.02, 0.60, true}}));
    leftEngine.OnFrame(Frame(20, {{1, 0.02, 0.575, true}}));
    Require(
        leftSink.adjustments.empty(),
        "left edge activated below the intent threshold");
    leftEngine.OnFrame(Frame(40, {{1, 0.02, 0.565, true}}));
    Require(
        leftSink.adjustments.size() == 1,
        "left edge did not activate after the intent threshold");
    Require(
        std::abs(leftSink.adjustments.front() - 3.5) < 0.001,
        "left edge did not preserve movement from initial contact");

    FakeSink rightSink;
    GestureEngine rightEngine(Config{}, rightSink);
    rightEngine.OnFrame(Frame(0, {{1, 0.98, 0.60, true}}));
    rightEngine.OnFrame(Frame(20, {{1, 0.98, 0.575, true}}));
    Require(
        rightSink.adjustments.empty(),
        "right edge activated below the intent threshold");
    rightEngine.OnFrame(Frame(40, {{1, 0.98, 0.565, true}}));
    Require(
        rightSink.Count("edge-begin:volume") == 1,
        "right edge did not activate after the intent threshold");
    Require(
        std::abs(rightSink.adjustments.front() - 0.0175) < 0.0001,
        "right edge did not apply the reduced volume sensitivity");
}

void TestHorizontalPalmMotionCancels() {
    FakeSink sink;
    GestureEngine engine(Config{}, sink);
    engine.OnFrame(Frame(0, {{1, 0.02, 0.60, true}}));
    engine.OnFrame(Frame(20, {{1, 0.05, 0.59, true}}));
    engine.OnFrame(Frame(40, {{1, 0.05, 0.52, true}}));
    Require(
        sink.Count("suppress-cancel") == 1,
        "horizontal edge motion was not cancelled");
    Require(sink.adjustments.empty(), "cancelled palm motion adjusted an action");
}

void TestJsonComments() {
    const json::Value value = json::Parse(
        "{\n"
        "  // line comment\n"
        "  \"enabled\": true,\n"
        "  /* block comment */\n"
        "  \"url\": \"https://example.test/path\",\n"
        "  \"amount\": 2.0 // trailing comment\n"
        "}\n");
    Require(value.IsObject(), "commented JSON did not produce an object");
    const auto& object = value.AsObject();
    Require(object.at("enabled").AsBool(), "line comment corrupted a value");
    Require(
        object.at("url").AsString() == "https://example.test/path",
        "comment syntax was recognized inside a string");
    Require(object.at("amount").AsNumber() == 2.0, "trailing comment corrupted a number");
}

void TestRegionDoesNotSwitch() {
    FakeSink sink;
    GestureEngine engine(Config{}, sink);
    engine.OnFrame(Frame(0, {{1, 0.5, 0.5, true}}));
    engine.OnFrame(Frame(20, {{1, 0.02, 0.3, true}}));
    engine.OnFrame(Frame(30, {}));
    Require(sink.events.empty(), "an in-progress touch switched into an edge region");
}

void TestCornerDoubleTap() {
    FakeSink sink;
    GestureEngine engine(Config{}, sink);
    engine.OnFrame(Frame(0, {{1, 0.02, 0.02, true}}));
    engine.OnFrame(Frame(40, {}));
    engine.OnFrame(Frame(180, {{2, 0.02, 0.02, true}}));
    engine.OnFrame(Frame(220, {}));
    Require(sink.Count("suppress-discard") == 2, "corner taps were not discarded");
    Require(sink.Count("suppress-cancel") == 0, "a corner click was replayed");
    Require(sink.Count("suppress-end") == 0, "corner suppression used delayed release");
    Require(sink.Count("trigger:ctrl-f12") == 1, "corner double tap did not trigger");
}

void TestCornerSingleTapIsDiscarded() {
    FakeSink sink;
    GestureEngine engine(Config{}, sink);
    engine.OnFrame(Frame(0, {{1, 0.98, 0.02, true}}));
    engine.OnFrame(Frame(40, {}));
    Require(sink.Count("suppress-discard") == 1, "corner single tap was not discarded");
    Require(sink.Count("suppress-cancel") == 0, "corner single tap was replayed");
    Require(sink.Count("trigger:edge-ctrl-w") == 0, "corner single tap triggered an action");
}

void TestCornerTripleTapTriggersOnSecondTap() {
    FakeSink sink;
    Config config;
    config.doubleTap.intervalMs = 600;
    GestureEngine engine(config, sink);
    engine.OnFrame(Frame(0, {{1, 0.98, 0.02, true}}));
    engine.OnFrame(Frame(40, {}));
    engine.OnFrame(Frame(180, {{2, 0.98, 0.02, true}}));
    engine.OnFrame(Frame(220, {}));
    Require(
        sink.Count("trigger:edge-ctrl-w") == 1,
        "corner action did not trigger on the second tap");
    engine.OnFrame(Frame(300, {{3, 0.98, 0.02, true}}));
    engine.OnFrame(Frame(340, {}));
    Require(
        sink.Count("trigger:edge-ctrl-w") == 1,
        "third tap should start a new double-tap sequence");
}

void TestCornerExpiredTapDoesNotRequireTripleTap() {
    FakeSink sink;
    Config config;
    config.doubleTap.intervalMs = 600;
    GestureEngine engine(config, sink);
    engine.OnFrame(Frame(0, {{1, 0.02, 0.02, true}}));
    engine.OnFrame(Frame(40, {}));
    engine.Tick(700);
    engine.OnFrame(Frame(800, {{2, 0.02, 0.02, true}}));
    engine.OnFrame(Frame(840, {}));
    Require(
        sink.Count("trigger:ctrl-f12") == 0,
        "expired first tap incorrectly triggered an action");
    engine.OnFrame(Frame(980, {{3, 0.02, 0.02, true}}));
    engine.OnFrame(Frame(1020, {}));
    Require(
        sink.Count("trigger:ctrl-f12") == 1,
        "standard double tap after timeout did not trigger on the second tap");
}

void TestCornerMovementIsDiscarded() {
    FakeSink sink;
    GestureEngine engine(Config{}, sink);
    engine.OnFrame(Frame(0, {{1, 0.98, 0.02, true}}));
    engine.OnFrame(Frame(20, {{1, 0.90, 0.12, true}}));
    Require(sink.Count("suppress-discard") == 1, "corner movement was not discarded");
    Require(sink.Count("suppress-cancel") == 0, "corner movement replayed a click");
}

void TestExpandedCornerRegion() {
    FakeSink sink;
    GestureEngine engine(Config{}, sink);
    engine.OnFrame(Frame(0, {{1, 0.16, 0.18, true}}));
    engine.OnFrame(Frame(40, {}));
    engine.OnFrame(Frame(180, {{2, 0.16, 0.18, true}}));
    engine.OnFrame(Frame(220, {}));
    Require(
        sink.Count("trigger:ctrl-f12") == 1,
        "expanded corner region did not trigger");
}

void TestThreeFingerDrag() {
    FakeSink sink;
    GestureEngine engine(Config{}, sink);
    engine.OnFrame(Frame(0, {
        {1, 0.30, 0.30, true},
        {2, 0.40, 0.30, true},
        {3, 0.50, 0.30, true},
    }));
    engine.OnFrame(Frame(20, {
        {1, 0.305, 0.302, true},
        {2, 0.405, 0.302, true},
        {3, 0.505, 0.302, true},
    }));
    Require(sink.Count("drag-begin") == 0, "three-finger drag ignored quarantine");
    engine.OnFrame(Frame(60, {
        {1, 0.34, 0.32, true},
        {2, 0.44, 0.32, true},
        {3, 0.54, 0.32, true},
    }));
    engine.OnFrame(Frame(70, {}));
    Require(sink.Count("drag-begin") == 1, "three-finger drag did not begin");
    Require(sink.Count("drag-move") == 1, "three-finger drag did not move");
    Require(sink.dragX > 0 && sink.dragY > 0, "three-finger drag moved in the wrong direction");
    Require(sink.Count("drag-end") == 1, "three-finger drag did not release");
}

void TestThreeFingerDragReleaseDelay() {
    FakeSink sink;
    Config config;
    config.threeFingerDrag.contactQuarantineMs = 0;
    config.threeFingerDrag.releaseDelayMs = 500;
    GestureEngine engine(config, sink);
    engine.OnFrame(Frame(0, {
        {1, 0.30, 0.30, true},
        {2, 0.40, 0.30, true},
        {3, 0.50, 0.30, true},
    }));
    engine.OnFrame(Frame(20, {
        {1, 0.34, 0.32, true},
        {2, 0.44, 0.32, true},
        {3, 0.54, 0.32, true},
    }));
    Require(sink.Count("drag-begin") == 1, "three-finger drag did not begin before release test");
    engine.OnFrame(Frame(40, {
        {1, 0.35, 0.32, true},
        {2, 0.45, 0.32, true},
    }));
    Require(sink.Count("drag-end") == 0, "three-finger drag released before delay");
    engine.Tick(539);
    Require(sink.Count("drag-end") == 0, "three-finger drag released early on tick");
    engine.Tick(540);
    Require(sink.Count("drag-end") == 1, "three-finger drag did not release after delay");
}

void TestThreeFingerDragRestartWithinDelay() {
    FakeSink sink;
    Config config;
    config.threeFingerDrag.contactQuarantineMs = 0;
    config.threeFingerDrag.releaseDelayMs = 500;
    GestureEngine engine(config, sink);
    engine.OnFrame(Frame(0, {
        {1, 0.30, 0.30, true},
        {2, 0.40, 0.30, true},
        {3, 0.50, 0.30, true},
    }));
    engine.OnFrame(Frame(20, {
        {1, 0.34, 0.32, true},
        {2, 0.44, 0.32, true},
        {3, 0.54, 0.32, true},
    }));
    engine.OnFrame(Frame(40, {
        {1, 0.35, 0.32, true},
        {2, 0.45, 0.32, true},
    }));
    engine.OnFrame(Frame(100, {
        {4, 0.36, 0.33, true},
        {5, 0.46, 0.33, true},
        {6, 0.56, 0.33, true},
    }));
    engine.OnFrame(Frame(130, {
        {4, 0.38, 0.34, true},
        {5, 0.48, 0.34, true},
        {6, 0.58, 0.34, true},
    }));
    Require(sink.Count("drag-begin") == 1, "restart should not press the button again");
    Require(sink.Count("drag-end") == 0, "restart within delay released the drag");
    Require(sink.Count("drag-move") >= 2, "restart within delay did not resume movement");
}

void TestThreeFingerDragInputTimeout() {
    FakeSink sink;
    Config config;
    config.threeFingerDrag.contactQuarantineMs = 0;
    config.threeFingerDrag.inputTimeoutMs = 120;
    GestureEngine engine(config, sink);
    engine.OnFrame(Frame(0, {
        {1, 0.30, 0.30, true},
        {2, 0.40, 0.30, true},
        {3, 0.50, 0.30, true},
    }));
    engine.OnFrame(Frame(20, {
        {1, 0.34, 0.32, true},
        {2, 0.44, 0.32, true},
        {3, 0.54, 0.32, true},
    }));
    engine.Tick(139);
    Require(sink.Count("drag-end") == 0, "three-finger drag timed out too early");
    engine.Tick(140);
    Require(sink.Count("drag-end") == 1, "three-finger drag input timeout did not release");
}

}  // namespace

int RunSelfTests() {
    const struct {
        const char* name;
        void (*test)();
    } tests[] = {
        {"short edge replay", TestShortEdgeReplays},
        {"edge activation", TestEdgeActivation},
        {"edge intent threshold", TestEdgeIntentThreshold},
        {"horizontal palm rejection", TestHorizontalPalmMotionCancels},
        {"JSON comments", TestJsonComments},
        {"region lock", TestRegionDoesNotSwitch},
        {"corner double tap", TestCornerDoubleTap},
        {"corner single tap discard", TestCornerSingleTapIsDiscarded},
        {"corner triple tap timing", TestCornerTripleTapTriggersOnSecondTap},
        {"corner expired tap timing", TestCornerExpiredTapDoesNotRequireTripleTap},
        {"corner movement discard", TestCornerMovementIsDiscarded},
        {"expanded corner region", TestExpandedCornerRegion},
        {"three-finger drag", TestThreeFingerDrag},
        {"three-finger drag release delay", TestThreeFingerDragReleaseDelay},
        {"three-finger drag restart", TestThreeFingerDragRestartWithinDelay},
        {"three-finger drag input timeout", TestThreeFingerDragInputTimeout},
    };

    int failures = 0;
    for (const auto& entry : tests) {
        try {
            entry.test();
            std::cout << "PASS: " << entry.name << '\n';
            Logger::Instance().Info(std::string("SELFTEST PASS: ") + entry.name);
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "FAIL: " << entry.name << ": " << error.what() << '\n';
            Logger::Instance().Error(
                std::string("SELFTEST FAIL: ") + entry.name + ": " + error.what());
        }
    }
    std::cout << (failures == 0 ? "All self-tests passed.\n" : "Self-tests failed.\n");
    return failures == 0 ? 0 : 1;
}

}  // namespace edge
