#include <mkw/race_replay.hpp>

namespace mkw {
namespace {
// GhostWriter tuples: face buttons and stick hold 255 frames, the trick stream a 12-bit
// duration beside the trick value (the same encoding GhostRecorder writes into RKGs).
constexpr uint16_t RunLimit[3] = {0xff, 0xff, 0xfff};
constexpr uint8_t Neutral[3] = {0, 0x77, 0};   // no buttons, centred stick, no trick
uint16_t tuple(unsigned stream, uint8_t value, uint16_t length) {
    return stream == 2 ? uint16_t((value | (length >> 8)) << 8 | (length & 0xff)) : uint16_t(value << 8 | length);
}
}

void ReplayInputs::reset() {
    for (auto& s : streams_) s = Stream{};
    frames_ = 0;
    full_ = playing_ = false;
}

unsigned ReplayInputs::bytes() const {
    unsigned tuples = 0;
    for (const auto& s : streams_) tuples += unsigned(s.tuples.size()) + (s.length ? 1u : 0u);
    return 2 * tuples;
}

void ReplayInputs::push(const GhostFrame& f) {
    if (full_ || playing_) return;
    const uint8_t values[3] = {uint8_t(f.buttons & 0xf), uint8_t((f.stickX & 0xf) << 4 | (f.stickY & 0xf)), uint8_t((f.trick & 7) << 4)};
    for (unsigned i = 0; i < 3; ++i) {
        auto& s = streams_[i];
        if (s.length && s.value == values[i] && s.length < RunLimit[i]) { ++s.length; continue; }
        if (s.length) s.tuples.push_back(tuple(i, s.value, s.length));
        s.value = values[i];
        s.length = 1;
    }
    ++frames_;
    // GhostWriter_writeFrame: state 3 once the tuples plus the 6-byte stream header fill 0x276C.
    full_ = bytes() + 6 >= WriterBytes;
}

void ReplayInputs::close() {
    for (unsigned i = 0; i < 3; ++i) {
        auto& s = streams_[i];
        if (s.length) s.tuples.push_back(tuple(i, s.value, s.length));
        s.length = 0;
    }
}

void ReplayInputs::rewind() {
    if (!playing_) close();
    playing_ = true;
    for (auto& s : streams_) { s.read = 0; s.left = 0; s.current = 0; }
}

GhostFrame ReplayInputs::next() {
    uint8_t values[3];
    for (unsigned i = 0; i < 3; ++i) {
        auto& s = streams_[i];
        if (!s.left && s.read < s.tuples.size()) {
            const uint16_t t = s.tuples[s.read++];
            s.current = i == 2 ? uint8_t(t >> 8 & 0xf0) : uint8_t(t >> 8);
            s.left = i == 2 ? uint16_t((t >> 8 & 0xf) << 8 | (t & 0xff)) : uint16_t(t & 0xff);
        }
        if (s.left) { --s.left; values[i] = s.current; }
        else values[i] = Neutral[i];
    }
    return {uint8_t(values[0] & 0xf), uint8_t(values[1] >> 4), uint8_t(values[1] & 0xf), uint8_t(values[2] >> 4)};
}

float ReplayInputs::consumed() const {
    unsigned read = 0;
    for (const auto& s : streams_) read += s.read;
    return float(2 * read) / float(WriterBytes);
}

bool ReplayLoop::step(const ReplayEndInput& in) {
    if (kind_ == ReplayKind::None) return false;
    if (waiting_) {
        // The reinit was scheduled for 60 x (seconds left + 1.45): count the tail once it ends.
        if (in.fanfare) return false;
        waiting_ = false;
        delay_ = int(FanfareTailFrames);
        return false;
    }
    if (delay_ < 0) {
        if (kind_ == ReplayKind::Run) {
            const bool stream = replayStreamEnded(kind_, in.stage, in.consumed);
            if ((in.pageActive && in.raceOver) || stream) {
                // fn_1_1E9374 returns -1.0 (0x808AEC54) without a goal fanfare: then only +0x7C restarts.
                if (in.fanfare) { waiting_ = true; return false; }
                if (stream) delay_ = 0;
            }
        } else if (in.pageActive && in.raceOver) {
            delay_ = int(GhostRestartFrames);
            hud_ = true;
        }
        if (delay_ != 0) return false;
    } else if (--delay_ > 0) {
        return false;
    }
    delay_ = -1;
    hud_ = false;
    return true;
}

RkgTime GhostDiffTime::add(RkgTime a, RkgTime b) {
    unsigned ms = unsigned(a.ms) + b.ms, sec = unsigned(a.sec) + b.sec, min = unsigned(a.min) + b.min;
    if (ms > 999) { ms -= 1000; ++sec; }
    if (sec > 59) { sec -= 60; ++min; }
    if (min > 999) { min = 999; sec = 59; ms = 999; }
    return {uint16_t(min), uint8_t(sec), uint16_t(ms)};
}

RkgTime GhostDiffTime::sub(RkgTime a, RkgTime b) {
    int ms = int(a.ms) - int(b.ms), sec = int(a.sec) - int(b.sec), min = int(a.min) - int(b.min);
    if (ms < 0) { ms += 1000; --sec; }
    if (sec < 0) { sec += 60; --min; }
    if (min < 0) return {};
    return {uint16_t(min), uint8_t(sec), uint16_t(ms)};
}

void GhostDiffTime::reset(bool active, const std::array<RkgTime, 5>& ghostLaps, unsigned ghostLapCount, unsigned maxLap) {
    *this = GhostDiffTime{};
    active_ = active;
    ghostLaps_ = ghostLaps;
    ghostLapCount_ = ghostLapCount;
    maxLap_ = maxLap;
}

void GhostDiffTime::lapDone(unsigned lap, RkgTime playerSplit) {
    // The ghost file keeps five lap Times; a lap past them adds nothing.
    const RkgTime ghostLap = lap >= 1 && lap <= ghostLaps_.size() ? ghostLaps_[lap - 1] : RkgTime{};
    ghostTotal_ = add(ghostTotal_, ghostLap);
    playerTotal_ = add(playerTotal_, playerSplit);
    const bool ahead = rkgMilliseconds(playerTotal_) < rkgMilliseconds(ghostTotal_);
    look_ = ahead ? Look::Ahead : Look::Behind;
    shown_ = ahead ? sub(ghostTotal_, playerTotal_) : sub(playerTotal_, ghostTotal_);
    frame_ = 0;
}

std::array<char16_t, 10> GhostDiffTime::text() const {
    unsigned min = shown_.min, sec = shown_.sec, ms = shown_.ms;
    if (min >= 100) { min = 99; sec = 59; ms = 999; }   // fn_1_350530
    auto digit = [](unsigned d) { return char16_t(Digit0 + d); };
    return {look_ == Look::Ahead ? Minus : Plus, digit(min / 10), digit(min % 10), MinuteMark, digit(sec / 10), digit(sec % 10),
            SecondMark, digit(ms / 100), digit(ms / 10 % 10), digit(ms % 10)};
}
}
