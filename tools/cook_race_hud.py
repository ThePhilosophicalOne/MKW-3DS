"""Recover the small single-player race HUD from locally extracted Nintendo layouts.

BRLYT, BRLAN and BRFNT offsets follow the bundled NW4R parser. No substituted
system fonts or hand drawn countdown glyphs are used.
"""
import io
import math
import struct
from pathlib import Path

from PIL import Image
from gclib.gx_enums import ImageFormat, PaletteFormat
from gclib.texture_utils import decode_image
from cook_effects import entries, effect


def sections(data):
    offset = struct.unpack_from(">H", data, 12)[0]
    while offset < len(data):
        size = struct.unpack_from(">I", data, offset + 4)[0]
        if size < 8 or offset + size > len(data):
            raise ValueError("Invalid NW4R section")
        yield data[offset:offset+4], offset, offset+8
        offset += size


def string(data, offset):
    return data[offset:].split(b"\0", 1)[0].decode("ascii")


def layout(path):
    data = path.read_bytes()
    panes = {}
    for tag, _, start in sections(data):
        if tag not in (b"pan1", b"pic1", b"txt1"):
            continue
        name = string(data, start+4)
        values = struct.unpack_from(">10f", data, start+28)
        pane = dict(zip(("x", "y", "z", "rx", "ry", "rz", "sx", "sy", "w", "h"), values))
        pane["alpha"] = data[start+2]
        if tag == b"txt1":
            pane["top"], pane["bottom"] = struct.unpack_from(">2I", data, start+84)
        panes[name] = pane
    return panes


def variant(path, name):
    data = path.read_bytes()
    table, strings = struct.unpack_from(">2H", data, 14)
    count = struct.unpack_from(">H", data, table+2)[0]
    for i in range(count):
        start = table+12+i*60
        if string(data, strings+struct.unpack_from(">H", data, start)[0]) == name:
            return struct.unpack_from(">5f", data, start+32)  # 16:9 artist transform
    raise ValueError("Missing original HUD variant " + name)


def animation(path):
    data = path.read_bytes()
    tracks = {}
    for tag, block, start in sections(data):
        if tag != b"pai1":
            continue
        duration, _, _, _, count, table = struct.unpack_from(">HBBHHI", data, start)
        for i in range(count):
            bind = block+struct.unpack_from(">I", data, block+table+4*i)[0]
            name = string(data, bind)
            for j in range(data[bind+20]):
                anim = bind+struct.unpack_from(">I", data, bind+24+4*j)[0]
                kind = data[anim:anim+4].decode()
                for k in range(data[anim+4]):
                    track = anim+struct.unpack_from(">I", data, anim+8+4*k)[0]
                    target, curve = data[track+1], data[track+2]
                    count = struct.unpack_from(">H", data, track+4)[0]
                    frame = track+struct.unpack_from(">I", data, track+8)[0]
                    fmt, stride = (">3f", 12) if curve == 2 else (">fHH", 8)
                    tracks[(name, kind, target)] = [struct.unpack_from(fmt, data, frame+n*stride) for n in range(count)]
    return duration, tracks


def sample(keys, frame):
    if frame < keys[0][0]:
        return keys[0][1]
    for i in range(1, len(keys)):
        if frame < keys[i][0]:
            f0, v0, t0 = keys[i-1]
            f1, v1, t1 = keys[i]
            span = f1-f0
            t = (frame-f0)/span
            return ((2*t**3-3*t**2+1)*v0 + (t**3-2*t**2+t)*t0*span
                    + (-2*t**3+3*t**2)*v1 + (t**3-t**2)*t1*span)
    return keys[-1][1]


def font_strings(path, labels):
    data = path.read_bytes()
    glyphs, widths, mapping = [], {}, {}
    for tag, _, start in sections(data):
        if tag == b"TGLP":
            cw, ch, _, _, size, count, fmt, nx, ny, w, h, pixels = struct.unpack_from(">4BI6HI", data, start)
            for i in range(count):
                sheet = decode_image(io.BytesIO(data[pixels+i*size:pixels+(i+1)*size]),
                                     io.BytesIO(), ImageFormat(fmt), PaletteFormat(0), 0, w, h).convert("RGBA")
                for y in range(ny):
                    for x in range(nx):
                        glyphs.append(sheet.crop((x*(cw+1), y*(ch+1), x*(cw+1)+cw, y*(ch+1)+ch)))
        elif tag == b"CWDH":
            first, last = struct.unpack_from(">2H", data, start)
            for i in range(first, last+1):
                widths[i] = struct.unpack_from(">bBb", data, start+8+(i-first)*3)
        elif tag == b"CMAP":
            first, last, kind = struct.unpack_from(">3H", data, start)
            if kind == 0:
                begin = struct.unpack_from(">H", data, start+12)[0]
                mapping.update({i: begin+i-first for i in range(first, last+1)})
            elif kind == 1:
                mapping.update({i: struct.unpack_from(">H", data, start+12+2*(i-first))[0] for i in range(first, last+1)})
            else:
                count = struct.unpack_from(">H", data, start+12)[0]
                mapping.update(struct.unpack_from(">2H", data, start+14+4*i) for i in range(count))
    result = {}
    for label in labels:
        indices = [mapping[ord(c)] for c in label]
        image = Image.new("RGBA", (sum(widths[i][2] for i in indices), ch))
        x = 0
        for i in indices:
            left, width, advance = widths[i]
            image.paste(glyphs[i].crop((0, 0, width, ch)), (x+left, 0))
            x += advance
        result[label] = image
    return result


def font_cell(path):
    data = path.read_bytes()
    for tag, _, start in sections(data):
        if tag == b"TGLP":
            return struct.unpack_from(">2B", data, start)
    raise ValueError("No glyph sheet in " + str(path))


def text_pane(path, name):
    """A txt1 pane of a BRLYT: centre, scale, alpha, text position and font size (layout units)."""
    data = path.read_bytes()
    for tag, _, start in sections(data):
        if tag == b"txt1" and string(data, start+4) == name:
            x, y, _, _, _, _, sx, sy, w, h = struct.unpack_from(">10f", data, start+28)
            return {"x": x, "y": y, "sx": sx, "sy": sy, "w": w, "h": h, "alpha": data[start+2],
                    "position": data[start+0x4C], "font": struct.unpack_from(">2f", data, start+0x5C)}
    raise ValueError("Missing text pane %s in %s" % (name, path))


def material_colors(path, name):
    """TEV colours C0 and C1 (RGBA) of a BRLYT material."""
    data = path.read_bytes()
    for tag, block, start in sections(data):
        if tag != b"mat1":
            continue
        for i in range(struct.unpack_from(">H", data, start)[0]):
            entry = block+struct.unpack_from(">I", data, start+4+4*i)[0]
            if data[entry:entry+20].split(b"\0")[0].decode("ascii") == name:
                colors = struct.unpack_from(">8h", data, entry+20)
                return list(colors[:4]), list(colors[4:])
    raise ValueError("Missing material %s in %s" % (name, path))


def time_trial_layout(ui, localized, scale, kanji, evidence):
    """Release 2 race-side Time Trial HUD: the ghost time difference, the in-race GhostMessage and
    the race timer's lap colour, from the original BRCTR/BRLYT/BRLAN (findings/r2_race_plan.md)."""
    def packed(channels):
        return sum(max(0, min(255, round(c))) << (24-8*i) for i, c in enumerate(channels))
    kcw, kch = font_cell(kanji)
    lines = ["// Release 2 Time Trial HUD. A pose is the text's anchor in 3DS pixels (diff: centre; message:",
             "// top-left), the drawn width per pixel of a kart_kanji_font glyph cell, and the text height.",
             "struct HudTextPose {float x,y,scaleX,height;};"]
    # CtrlRaceGhostDiffTime: TextTime.brctr "TimeDiffGhost" over digital_font_number.brlyt "number"
    # (text position 4 = centred), font size 43 x 51; the glyphs are kart_kanji_font picture characters.
    digital = ui/"blyt/digital_font_number.brlyt"
    x, y, _, sx, sy = variant(ui/"ctrl/TextTime.brctr", "TimeDiffGhost")
    number = text_pane(digital, "number")
    if number["position"] != 4:
        raise ValueError("TimeDiffGhost text is no longer centred")
    fw, fh = number["font"]
    lines.append("inline constexpr HudTextPose HudDiffText{%.8ff,%.8ff,%.8ff,%.8ff};" % (
        200+(x+number["x"]*sx)*scale, 120-(y+number["y"]*sy)*scale,
        fw/kcw*number["sx"]*sx*scale, fh*number["sy"]*sy*scale))
    # good_score / bad_score (flash_c_change 0 / 1): pane alpha and the material's C0 / C1 per frame.
    c0d, c1d = material_colors(digital, "number")
    lines.append("struct HudDiffFrame {float alpha;uint32_t color0,color1;};")
    clips = []
    for clip in ("good_score", "bad_score"):
        path = ui/f"anim/digital_font_number_{clip}.brlan"
        duration, tracks = animation(path)
        evidence.append(path)
        rows = []
        for frame in range(duration+1):
            read = lambda kind, target, default: sample(tracks[("number", kind, target)], frame) if ("number", kind, target) in tracks else default
            rows.append("{%.8ff,0x%08xu,0x%08xu}" % (read("RLVC", 16, number["alpha"])/255,
                        packed([read("RLMC", 4+i, c) for i, c in enumerate(c0d)]),
                        packed([read("RLMC", 8+i, c) for i, c in enumerate(c1d)])))
        clips.append(rows)
    if len(clips[0]) != len(clips[1]):
        raise ValueError("good_score and bad_score no longer have the same length")
    lines.append(f"inline constexpr std::array<std::array<HudDiffFrame,{len(clips[0])}>,2> HudDiffFrames{{{{")
    lines += ["    {{" + ",".join(rows) + "}}," for rows in clips]
    lines.append("}};")
    # GhostMessage.brctr "GhostMessage" over live_message.brlyt TextBox_00 (text position 0 = top-left).
    live = ui/"blyt/live_message.brlyt"
    x, y, _, sx, sy = variant(ui/"ctrl/GhostMessage.brctr", "GhostMessage")
    box = text_pane(live, "TextBox_00")
    if box["position"] != 0:
        raise ValueError("GhostMessage text is no longer top-left")
    fw, fh = box["font"]
    left = x+(box["x"]-box["w"]*box["sx"]/2)*sx
    top = y+(box["y"]+box["h"]*box["sy"]/2)*sy
    lines.append("inline constexpr HudTextPose HudGhostMessageText{%.8ff,%.8ff,%.8ff,%.8ff};" % (
        200+left*scale, 120-top*scale, fw/kcw*box["sx"]*sx*scale, fh*box["sy"]*sy*scale))
    c0, c1 = material_colors(live, "TextBox_00")
    lines.append("inline constexpr uint32_t HudGhostMessageColor0=0x%08xu,HudGhostMessageColor1=0x%08xu;" % (packed(c0), packed(c1)))
    # CtrlRaceTime eAFColor 'best' (game_image_number_best_lap.brlan, fn_1_2E84C4): material C1 per frame
    # on every digit pane (the same curve; time_01 is read), looping; 'normal' is plain white.
    path = localized/"anim/game_image_number_best_lap.brlan"
    duration, tracks = animation(path)
    if ("time_01", "RLMC", 9) not in tracks:
        raise ValueError("best_lap no longer animates the digits' C1")
    best = [packed([sample(tracks[("time_01", "RLMC", 8+i)], frame) if ("time_01", "RLMC", 8+i) in tracks else 255 for i in range(4)])
            for frame in range(duration)]
    lines.append(f"inline constexpr std::array<uint32_t,{duration}> HudLapBestColor1{{{{" + ",".join("0x%08xu" % v for v in best) + "}};")
    evidence += [ui/"ctrl/TextTime.brctr", digital, ui/"ctrl/GhostMessage.brctr", live, path]
    return lines


def cook_hud(root, output, manifest, sprite, image_sprite, digest):
    ui = root / "assets/race-ui/Race/game_image"
    localized = root / "assets/race-ui/Race_U/game_image"
    extras = manifest["hudExtras"] = {}
    sources = [("frame", ui/"timg/tt_item_box_glass_type_02.tpl"),
               ("lap", localized/"timg/tt_lap_E.tpl"),
               ("slash", localized/"timg/tt_d_number_3d_slash.tpl"),
               ("mushroom_two", ui/"timg/tt_item_kinoko_2.tpl")]
    for name, path in sources:
        extras[name] = sprite(path, "hud_"+name, output)
    font = root/"assets/race-ui/Font/tt_kart_font_rodan_ntlg_pro_b.brfnt"
    # CountGO texts: the countdown, FINISH! (Race.bmg 0x4B5) and, against another player's
    # ghost, YOU WIN! / YOU LOSE (0x4B6 / 0x4B7, RacePage_beforeCalc PAL 0x80856CEC).
    labels = {"count_3":"3", "count_2":"2", "count_1":"1", "go":"GO!", "finish":"FINISH!",
              "you_win":"YOU WIN!", "you_lose":"YOU LOSE"}
    messages = (root/"assets/race-ui/Race_U/message/Race.bmg").read_bytes()
    glyphs = font_strings(font, labels.values())
    for name, label in labels.items():
        if label.encode("utf-16be")+b"\0\0" not in messages:
            raise ValueError("Countdown text missing from source BMG: " + label)
        record = image_sprite(glyphs[label], "hud_"+name, output)
        record.update(source=font.relative_to(root).as_posix(), source_sha256=digest(font), text=label)
        extras[name] = record
    # The ghost time difference (CtrlRaceGhostDiffTime, PAL 0x807EE548): Common.bmg 0x25B3 / 0x25B4
    # are a sign and nine digit messages (fn_1_350530: 0x2580+d, 0x258A ', 0x258B "), each one
    # picture-font character (BMG escape group 1). Only kart_kanji_font has them (U+2460..U+246E).
    kanji = root/"assets/race-ui/Font/kart_kanji_font.brfnt"
    common = (root/"assets/race-ui/Race_U/message/Common.bmg").read_bytes()
    diff = {f"diff_{d}": chr(0x2460+d) for d in range(10)}
    diff.update(diff_minute="⑪", diff_second="⑫", diff_minus="⑭", diff_plus="⑮")
    diff_glyphs = font_strings(kanji, diff.values())
    for name, glyph in diff.items():
        if bytes([0, 0x1a, 8, 1, 0, 0]) + glyph.encode("utf-16be") not in common:
            raise ValueError("Time difference glyph missing from Common.bmg: U+%04X" % ord(glyph))
        record = image_sprite(diff_glyphs[glyph], "hud_"+name, output)
        record.update(source=kanji.relative_to(root).as_posix(), source_sha256=digest(kanji), text="U+%04X" % ord(glyph))
        extras[name] = record
    # The Time Trial race page's GhostMessage (RacePage_initControls 0x80857CC0, bit 0x1000):
    # Race.bmg 0x45F in live_message.brlyt's TextBox_00 (kart_kanji_font).
    ghost_text = "Unable to create a ghost."
    if ghost_text.encode("utf-16be")+b"\0\0" not in messages:
        raise ValueError("Ghost message missing from source BMG: " + ghost_text)
    record = image_sprite(font_strings(kanji, [ghost_text])[ghost_text], "hud_ghost_message", output)
    record.update(source=kanji.relative_to(root).as_posix(), source_sha256=digest(kanji), text=ghost_text)
    extras["ghost_message"] = record

    # The Blooper overlay lives in REFT/REFF, not the UI archive. Preserve its
    # original alpha mask and every baked B splat scale/fade sample.
    reft_path = root/"assets/common/Effect/RKRace.breft"
    reff_path = reft_path.with_suffix(".breff")
    reft, reff = reft_path.read_bytes(), reff_path.read_bytes()
    textures, definitions = entries(reft), entries(reff)
    ink_effect = effect(reff, definitions, "rk_gessoB_1P")
    offset, _ = textures["gessoSumi2I4"]
    w,h,size = struct.unpack_from(">HHI",reft,offset+4)
    fmt,pf,count,psize = struct.unpack_from(">BBHI",reft,offset+12)
    ink = decode_image(io.BytesIO(reft[offset+32:offset+32+size]),
                       io.BytesIO(reft[offset+32+size:offset+32+size+psize]),
                       ImageFormat(fmt),PaletteFormat(pf),count,w,h).convert("RGBA")
    record = image_sprite(ink,"hud_ink",output)
    record.update(source=reft_path.relative_to(root).as_posix(), source_sha256=digest(reft_path), sourceTexture="gessoSumi2I4")
    extras["ink"] = record
    curves = [bytes.fromhex(c) for c in ink_effect["curves"]]
    ink_scale = next(c for c in curves if c[:4] == bytes.fromhex("ab180303"))
    ink_alpha = next(c for c in curves if c[:4] == bytes.fromhex("ab030001"))
    ink_frames = [list(struct.unpack_from(">2f",ink_scale,32+8*i))+[ink_alpha[32+i]/255] for i in range(450)]

    # Keep the source's uniform shape scale and corner offsets. Its 832x456
    # widescreen canvas is adapted to 400x240, whose aspect is 5:3, by anchoring
    # left/right HUD groups independently (never stretching the glyphs).
    scale = 240/456
    def group(control, variant_name, side):
        x, y, _, sx, sy = variant(ui/"ctrl"/(control+".brctr"), variant_name)
        return ((x+416)*scale if side == "left" else 400-(416-x)*scale,
                (228-y)*scale, sx*scale, sy*scale)
    item = group("item_window_new", "CtrlRaceItemWindow_1_0", "left")
    lap = group("lap_number", "CtrlRaceLap_1_0", "right")
    rank = group("position", "CtrlRaceRankNum_1_0", "left")
    lp = layout(localized/"blyt/game_image_lap.brlyt")
    rp = layout(localized/"blyt/game_image_position.brlyt")
    rects = {}
    def rect(name, group_pose, pane, parent=None):
        gx, gy, sx, sy = group_pose
        px, py = (parent["x"], parent["y"]) if parent else (0, 0)
        w, h = pane["w"]*pane["sx"]*sx, pane["h"]*pane["sy"]*sy
        rects[name] = [gx+(px+pane["x"])*sx-w/2, gy-(py+pane["y"])*sy-h/2, w, h]
    ip = layout(ui/"blyt/item_window.brlyt")
    rect("ItemFrame", item, ip["hilight_next"])
    rect("ItemIcon", item, ip["item_next"])
    rect("LapCurrent", lap, lp["race_null"])
    rect("LapLabel", lap, lp["lap_text"], lp["race_null"])
    rect("LapSlash", lap, lp["slash"], lp["race_null"])
    rect("LapTotal", lap, lp["lap_riight"], lp["race_null"])
    rect("Rank", rank, rp["position"], rp["race_null"])
    rect("RankShadow", rank, rp["position_sha"], rp["race_null"])

    panes = layout(ui/"blyt/go.brlyt")
    duration, tracks = animation(ui/"anim/go_fade_in.brlan")
    frames = []
    def packed(channels):
        return sum(max(0,min(255,round(c))) << (24-8*i) for i,c in enumerate(channels))
    for frame in range(duration):
        layers = []
        for name, c0, c1 in [("text_00",[250,250,250,0],[255,255,255,255]),
                             ("text_01",[70,70,70,0],[255,137,137,0]),
                             ("text_light",[255,255,255,0],[255,255,255,255])]:
            pane = panes[name]
            read = lambda kind, target, default: sample(tracks[(name,kind,target)],frame) if (name,kind,target) in tracks else default
            c0 = [read("RLMC",4+i,c) for i,c in enumerate(c0)]
            c1 = [read("RLMC",8+i,c) for i,c in enumerate(c1)]
            layers.append([pane["x"]*scale, -pane["y"]*scale, read("RLPA",6,pane["sx"])*scale,
                           read("RLVC",16,pane["alpha"])/255, pane["top"],pane["bottom"],packed(c0),packed(c1)])
        frames.append(layers)
    lines = ["#pragma once", "#include <array>", "#include <cstdint>", "namespace mkw {",
             "// Generated from original BRCTR/BRLYT/BRLAN; see race-items.json hudLayout.",
             "struct HudRect {float x,y,w,h;};"]
    for name, values in rects.items():
        lines.append("inline constexpr HudRect Hud%s{%s};" % (name, ",".join(f"{v:.8f}f" for v in values)))
    lines += ["struct HudCountLayer {float x,y,scale,alpha;uint32_t top,bottom,color0,color1;};",
              f"inline constexpr std::array<std::array<HudCountLayer,3>,{duration}> HudCountFrames{{{{"]
    for layers in frames:
        rows = ["{"+",".join([*(f"{v:.8f}f" for v in layer[:4]),*(f"0x{v:08x}u" for v in layer[4:])])+"}" for layer in layers]
        lines.append("    {{"+",".join(rows)+"}},")
    lines += ["}};", "struct HudInkFrame {float scaleX,scaleY,alpha;};",
              "inline constexpr std::array<HudInkFrame,450> HudInkFrames{{"]
    lines += ["    {"+",".join(f"{v:.8f}f" for v in frame)+"}," for frame in ink_frames]
    lines += ["}};",f"inline constexpr float HudInkHalfExtent={ink_effect['size'][0]:.8f}f;",
              f"inline constexpr float HudInkDepth={-ink_effect['translate'][2]:.8f}f;"]
    evidence_tt = []
    lines += time_trial_layout(ui, localized, scale, kanji, evidence_tt)
    lines += ["}", ""]
    (root/"include/mkw/race_hud_layout.hpp").write_text("\n".join(lines))
    evidence = [ui/"ctrl/item_window_new.brctr",ui/"ctrl/lap_number.brctr",ui/"ctrl/position.brctr",
                ui/"blyt/item_window.brlyt",localized/"blyt/game_image_lap.brlyt",localized/"blyt/game_image_position.brlyt",
                ui/"blyt/go.brlyt",ui/"anim/go_fade_in.brlan",font,kanji,*evidence_tt]
    manifest["hudLayout"] = {"sourceCanvas":[832,456],"targetCanvas":[400,240],"uniformScale":scale,
                             "adaptation":"Uniform vertical scale; retain source left/right corner offsets at 5:3.",
                             "rectangles":rects,"countdownFrames":frames,
                             "sources":[{"path":p.relative_to(root).as_posix(),"sha256":digest(p)} for p in evidence]}
    manifest["blooperPresentation"] = {"effect":ink_effect["name"], "definitionSource":reff_path.relative_to(root).as_posix(),
                                       "definitionSha256":digest(reff_path),"halfExtent":ink_effect["size"],
                                       "cameraTranslation":ink_effect["translate"],"frames":ink_frames,
                                       "limitations":["Central source splat only; additional randomized droplet emitters and indirect UV distortion are not implemented.",
                                                       "Gameplay onset/duration is separate from the 450-frame source splat animation."]}
    manifest["countdownNote"] = "Original Race_U BMG strings, BRFNT glyphs and 70-frame BRLAN scale/alpha/color tracks. 60-tick numeral cadence follows native race countdown; GO begins on unlocked physics."
