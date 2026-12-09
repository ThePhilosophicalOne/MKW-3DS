#pragma once
// Release 2 hand-off (PAGES): DATA's Time Trial types (time_trial_ghost.hpp) as the
// views the pages draw. main.cpp (RACE) calls these; they hold no state.
//  - Ghost list page 0x71: fillUiGhostList(menuList, ghostList(), course) when the page opens.
//  - Splits / board / end menu: flowTimeTrialView(commit(...), board(...), licence name)
//    at RaceResultsFlow::EventFill, then RaceResultsFlow::fillTimeTrial.
#include <mkw/menu_ui.hpp>
#include <mkw/race_results.hpp>
#include <mkw/time_trial_ghost.hpp>
#include <cstddef>

namespace mkw {
// A Mii name (UTF-16, cut at the first NUL) as UTF-8.
inline void ttUtf8Name(const std::array<char16_t, 10>& name, char* out, std::size_t size) {
    std::size_t n = 0;
    for (const char16_t c : name) {
        if (!c) break;
        const unsigned v = c, need = v < 0x80 ? 1u : v < 0x800 ? 2u : 3u;
        if (n + need >= size) break;
        if (need == 1) out[n++] = char(v);
        else if (need == 2) { out[n++] = char(0xC0 | (v >> 6)); out[n++] = char(0x80 | (v & 0x3F)); }
        else { out[n++] = char(0xE0 | (v >> 12)); out[n++] = char(0x80 | ((v >> 6) & 0x3F)); out[n++] = char(0x80 | (v & 0x3F)); }
    }
    if (size) out[n] = 0;
}
inline FlowTime flowTime(const RkgTime& t, bool valid = true) { return {t.min, t.sec, t.ms, valid}; }
inline FlowBoardRow flowBoardRow(const TtBoardRow& r) {
    FlowBoardRow out;
    out.time = flowTime(r.time, r.valid);
    out.character = r.character;
    out.vehicle = r.vehicle;
    out.wheel = r.controller == 0;   // handle_text 0x25F2 iff controller 0 (Wii Wheel)
    out.highlight = r.highlight;
    return out;
}
// The splits page, top-times board and their messages after TimeTrialSession::commit().
inline FlowTimeTrialView flowTimeTrialView(const TtRunResult& r, const TtBoard& board, const std::array<char16_t, 10>& licenseName) {
    FlowTimeTrialView v;
    v.total = flowTime(r.run.finish, r.valid);
    v.lapCount = 3;
    for (unsigned i = 0; i < 3; ++i) v.laps[i] = flowTime(r.run.laps[i], r.valid);
    v.newRecord = r.newRecord;
    v.bestLap = int8_t(r.bestLapIndex);
    v.ghostSaved = r.ghostSaved;
    ttUtf8Name(licenseName, v.name, sizeof v.name);
    for (unsigned i = 0; i < 5; ++i) v.top[i] = flowBoardRow(board.top[i]);
    v.bestLapRow = flowBoardRow(board.bestLap);
    v.expertAppeared = r.expertAppeared;
    return v;
}
// One GhostInfo sheet (fn_1_D25B8).
inline UiGhostEntry uiGhostEntry(const GhostEntry& e) {
    UiGhostEntry u;
    u.course = e.course;
    u.min = e.finish.min; u.sec = e.finish.sec; u.ms = e.finish.ms;
    u.character = e.character; u.vehicle = e.vehicle;
    u.wheel = e.controller == 0;
    u.nintendo = e.nintendo;
    u.country = e.country;
    u.isNew = e.isNew;
    ttUtf8Name(e.name, u.name, sizeof u.name);
    return u;
}
inline void fillUiGhostList(UiGhostList& out, const GhostList& list, unsigned course) {
    out = {};
    out.course = course;
    out.count = list.count() < out.entries.size() ? list.count() : unsigned(out.entries.size());
    for (unsigned i = 0; i < out.count; ++i) out.entries[i] = uiGhostEntry(*list.entry(i));
}
}
