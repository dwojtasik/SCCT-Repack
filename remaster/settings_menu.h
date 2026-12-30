// ------------------------------------------------------------------------------------------------
// settings_menu.h - the Remastered settings page put into Enhanced SCCT's options_PC.mgm (Magma's
// XML menu source) as it is loaded (settings_page.inc); without Enhanced SCCT (stock), into the game's
// own options menu carried in the DLL (remaster/res/options_PC.mgm). The file is one element per line:
// <TAG>value</TAG>, <TAG/>, <TAG> ... </TAG>; every element of a page is named by the CRC-32 of its
// name (ID). Changes:
//   - the settings pages with tabs (Display, Display advanced, Sounds, Enhanced, Controls keyboard
//     and joystick): ENHANCED moves to a second tab row (under DISPLAY), REMASTER is added next
//     to it, both under lines as the first row; page content reaching up into the second row moves
//     down below it;
//   - P_RemasteredSettings, made from Enhanced's page (frame, title, tabs, SAVE / DEFAULT), the
//     REMASTER tab pressed: its rows of RS_ROWS, under them a wide button per category (RS_CATS)
//     opening the category's page;
//   - a page per category, the same frame, the category's name above its rows (as the REMASTER
//     page's version; a sub-category's after its parent's: SUBTITLES > FONT), the category's rows:
//     checkboxes (Enhanced's), sliders (the Sounds page's, also narrower in grids of three
//     columns or half rows), dropdowns (the Display page's FPS limit: button, list, list scrollbar,
//     catch-all), headers; its sub-categories' buttons under them; BACK in the Display page's
//     ADVANCED row;
//   - every page's content in the middle of its room, in a darker panel sized to it.
// Stock (no Enhanced SCCT): remaster/res/options_PC.mgm, Enhanced's file made the game's own again
// (Enhanced's rows, pages and widescreen fills taken out, the game's places from its options_PC.mgb
// put back), its fourth tab in the first row REMASTER (no second row here); Enhanced's page there
// (never opened) only carries the templates (its checkboxes, the FPS limit dropdown, VOICE OPTIONS'
// wide button) and is the frame of ours, then dropped.
// Plain C++ (no Windows): also built on its own to check the output.
// ------------------------------------------------------------------------------------------------
#include <string>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>

struct MgNode {
    std::string tag, val;
    bool leaf = false;        // <TAG>val</TAG> (or <TAG/>: leaf with selfClose)
    bool selfClose = false;
    std::vector<MgNode> kids;
};

static unsigned MgCrc(const char* s) {
    unsigned crc = 0xFFFFFFFFu;
    for (; *s; s++) {
        crc ^= (unsigned char)*s;
        for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

static bool MgParse(const std::string& text, MgNode& root) {
    root = MgNode();
    root.tag = "ROOT";
    std::vector<MgNode*> st{&root};
    size_t p = 0;
    while (p < text.size()) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) e = text.size();
        std::string l = text.substr(p, e - p);
        p = e + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ' || l.back() == '\t')) l.pop_back();
        size_t b = 0;
        while (b < l.size() && (l[b] == ' ' || l[b] == '\t')) b++;
        l = l.substr(b);
        if (l.empty()) continue;
        if (l[0] != '<') return false;
        const size_t gt = l.find('>');
        if (gt == std::string::npos) return false;
        if (l[1] == '/') {                                   // </TAG>
            if (st.size() < 2 || st.back()->tag != l.substr(2, gt - 2)) return false;
            st.pop_back();
            continue;
        }
        if (l[gt - 1] == '/') {                              // <TAG/>
            MgNode n;
            n.tag = l.substr(1, gt - 2);
            n.leaf = n.selfClose = true;
            st.back()->kids.push_back(n);
            continue;
        }
        MgNode n;
        n.tag = l.substr(1, gt - 1);
        if (gt + 1 < l.size()) {                             // <TAG>val</TAG>
            const std::string close = "</" + n.tag + ">";
            if (l.size() < close.size() || l.compare(l.size() - close.size(), close.size(), close)) return false;
            n.leaf = true;
            n.val = l.substr(gt + 1, l.size() - close.size() - gt - 1);
            st.back()->kids.push_back(n);
            continue;
        }
        st.back()->kids.push_back(n);                        // <TAG>
        st.push_back(&st.back()->kids.back());
    }
    return st.size() == 1;
}

static void MgWrite(const MgNode& n, std::string& out) {
    for (const MgNode& k : n.kids) {
        if (k.leaf) {
            if (k.selfClose && k.val.empty()) out += "<" + k.tag + "/>\r\n";
            else out += "<" + k.tag + ">" + k.val + "</" + k.tag + ">\r\n";
            continue;
        }
        out += "<" + k.tag + ">\r\n";
        MgWrite(k, out);
        out += "</" + k.tag + ">\r\n";
    }
}

static MgNode* MgGet(MgNode& n, const char* tag) {
    for (MgNode& k : n.kids)
        if (k.tag == tag) return &k;
    return 0;
}

static std::string MgVal(const MgNode& n, const char* tag) {
    for (const MgNode& k : n.kids)
        if (k.tag == tag) return k.val;
    return "";
}

// A leaf child set (added after the NAME, or at the end, when missing).
static void MgSet(MgNode& n, const char* tag, const std::string& v) {
    if (MgNode* k = MgGet(n, tag)) { k->leaf = true; k->selfClose = false; k->val = v; return; }
    MgNode k;
    k.tag = tag;
    k.leaf = true;
    k.val = v;
    n.kids.push_back(k);
}

static void MgRename(MgNode& n, const std::string& name) {
    MgSet(n, "NAME", name);
    char id[16];
    snprintf(id, sizeof id, "%u", MgCrc(name.c_str()));
    MgSet(n, "ID", id);
}

static std::vector<MgNode*> MgChildren(MgNode& n) {
    std::vector<MgNode*> v;
    if (MgNode* c = MgGet(n, "CHILDREN"))
        for (MgNode& k : c->kids)
            if (k.tag != "COUNT") v.push_back(&k);
    return v;
}

static void MgRecount(MgNode& n) {
    if (MgNode* c = MgGet(n, "CHILDREN")) {
        int k = 0;
        for (MgNode& x : c->kids) k += x.tag != "COUNT";
        MgSet(*c, "COUNT", std::to_string(k));
    }
}

static MgNode* MgChild(MgNode& page, const char* name) {
    for (MgNode* k : MgChildren(page))
        if (MgVal(*k, "NAME") == name) return k;
    return 0;
}

static void MgAdd(MgNode& page, const MgNode& n) {
    if (MgNode* c = MgGet(page, "CHILDREN")) c->kids.push_back(n);
}

static std::vector<MgNode*> MgKeyframes(MgNode& n) {
    std::vector<MgNode*> v;
    if (MgNode* kf = MgGet(n, "KEYFRAMES"))
        for (MgNode& k : kf->kids)
            if (k.tag == "KEYFRAME") v.push_back(&k);
    return v;
}

static void MgAddTo(MgNode& k, const char* tag, int d) {
    if (MgNode* x = MgGet(k, tag)) x->val = std::to_string(atoi(x->val.c_str()) + d);
}

static void MgMove(MgNode& n, int dx, int dy) {
    for (MgNode* k : MgKeyframes(n)) {
        if (MgNode* p = MgGet(*k, "POSITION")) {
            int x = 0, y = 0;
            sscanf(p->val.c_str(), "%d %d", &x, &y);
            p->val = std::to_string(x + dx) + " " + std::to_string(y + dy);
        }
        MgAddTo(*k, "LEFT", dx);
        MgAddTo(*k, "RIGHT", dx);
        MgAddTo(*k, "TOP", dy);
        MgAddTo(*k, "BOTTOM", dy);
    }
}

// Top left of the first keyframe (POSITION, else LEFT / TOP); false: no keyframe.
static bool MgOrigin(MgNode& n, int& x, int& y) {
    std::vector<MgNode*> ks = MgKeyframes(n);
    if (ks.empty()) return false;
    if (MgNode* p = MgGet(*ks[0], "POSITION")) return sscanf(p->val.c_str(), "%d %d", &x, &y) == 2;
    if (!MgGet(*ks[0], "TOP")) return false;
    x = atoi(MgVal(*ks[0], "LEFT").c_str());
    y = atoi(MgVal(*ks[0], "TOP").c_str());
    return true;
}

// The highest point over all keyframes.
static bool MgTop(MgNode& n, int& top) {
    bool any = false;
    for (MgNode* k : MgKeyframes(n)) {
        int y;
        if (MgNode* p = MgGet(*k, "POSITION")) { int x; if (sscanf(p->val.c_str(), "%d %d", &x, &y) != 2) continue; }
        else if (MgGet(*k, "TOP")) y = atoi(MgVal(*k, "TOP").c_str());
        else continue;
        if (!any || y < top) top = y;
        any = true;
    }
    return any;
}

static void MgPlace(MgNode& n, int x, int y) {
    int ox, oy;
    if (MgOrigin(n, ox, oy)) MgMove(n, x - ox, y - oy);
}

// Every keyframe's rectangle set (LEFT / RIGHT / TOP / BOTTOM).
static void MgRect(MgNode& n, int l, int t, int r, int b) {
    for (MgNode* k : MgKeyframes(n)) {
        MgSet(*k, "LEFT", std::to_string(l));
        MgSet(*k, "RIGHT", std::to_string(r));
        MgSet(*k, "TOP", std::to_string(t));
        MgSet(*k, "BOTTOM", std::to_string(b));
    }
}

static void MgNeighbors(MgNode& n, unsigned up, unsigned down, unsigned left, unsigned right) {
    MgNode* nb = MgGet(n, "NEIGHBORS");
    if (!nb) { MgNode x; x.tag = "NEIGHBORS"; n.kids.push_back(x); nb = &n.kids.back(); }
    nb->leaf = nb->selfClose = false;
    nb->kids.clear();
    const char* tags[4] = {"UP", "DOWN", "LEFT", "RIGHT"};
    const unsigned ids[4] = {up, down, left, right};
    for (int i = 0; i < 4; i++)
        if (ids[i]) MgSet(*nb, tags[i], std::to_string(ids[i]));
    if (nb->kids.empty()) { nb->leaf = nb->selfClose = true; }
}

static unsigned MgNeighbor(MgNode& n, const char* dir) {
    if (MgNode* nb = MgGet(n, "NEIGHBORS")) return (unsigned)strtoul(MgVal(*nb, dir).c_str(), 0, 10);
    return 0;
}

// A tab button's page (its Activate's PushPage).
static void MgTabTarget(MgNode& button, unsigned page) {
    MgNode* eh = MgGet(button, "EVENTHANDLERS");
    MgNode* aeh = eh ? MgGet(*eh, "ACTIONEVENTHANDLER") : 0;
    MgNode* act = aeh ? MgGet(*aeh, "Activate") : 0;
    MgNode* acts = act ? MgGet(*act, "ACTIONS") : 0;
    MgNode* push = acts ? MgGet(*acts, "PushPage") : 0;
    MgNode* link = push ? MgGet(*push, "PAGELINK") : 0;
    if (link) MgSet(*link, "AREA", std::to_string(page));
}

// Every keyframe's POSITION set.
static void MgPos(MgNode& n, int x, int y) {
    for (MgNode* k : MgKeyframes(n))
        if (MgNode* p = MgGet(*k, "POSITION")) p->val = std::to_string(x) + " " + std::to_string(y);
    if (MgNode* p = MgGet(n, "POSITION")) p->val = std::to_string(x) + " " + std::to_string(y);   // (no keyframes)
}

static void MgRemove(MgNode& page, const char* name) {
    if (MgNode* c = MgGet(page, "CHILDREN"))
        for (size_t i = 0; i < c->kids.size(); i++)
            if (c->kids[i].tag != "COUNT" && MgVal(c->kids[i], "NAME") == name) { c->kids.erase(c->kids.begin() + i); return; }
}

static unsigned MgLink(MgNode& n) {
    MgNode* l = MgGet(n, "LINK");
    return l ? (unsigned)strtoul(MgVal(*l, "AREA").c_str(), 0, 10) : 0;
}

static void MgSetLink(MgNode& n, unsigned area) {
    if (MgNode* l = MgGet(n, "LINK")) MgSet(*l, "AREA", std::to_string(area));
}

// ------------------------------------------------------------------------------------------------
// Layout (640 x 480 page units)
static const int RS_ROW2_Y      = 76;    // second tab row
static const int RS_ROW2_BOTTOM = 94;    // its line
static const int RS_CONTENT_Y   = 97;    // page content starts below it
static const int RS_CONTENT_Y1  = 78;    // (stock: one tab row, its line at 75)
static int g_rsContentY = RS_CONTENT_Y;  // this menu's (RsBuildOptionsMenu)
static const int RS_CONTENT_END = 400;   // (content below is the bottom bar: left where it is)

// Tabs: three across the first row, two centred under them, all of one width.
static const int RS_TAB_W = 176;
static const int RS_TAB_STEP = RS_TAB_W + 3;                         // (a 1-unit line between)
static const int RS_TAB_X1[3] = {52, 52 + RS_TAB_STEP, 52 + 2 * RS_TAB_STEP};   // DISPLAY, CONTROLS, SOUNDS
static const int RS_TAB_X2[2] = {142, 142 + RS_TAB_STEP};            // ENHANCED, REMASTER

// A category's button opens its page (as Display's ADVANCED does: the page in place of this one);
// the page's BACK button opens its parent's page.
static const int RS_VALUE_X     = 534;   // checkbox values; checkboxes at RS_VALUE_X - 30
static const int RS_LIST_X      = 355;   // dropdown buttons, RS_LIST_W wide (the longest label: Portuguese's
static const int RS_LIST_W      = 210;   // QUALIDADE DOS REFLEXOS; the game's are 275 wide, ending where these do)
static const int RS_ITEM_X      = 56;    // the categories' buttons: RS_ITEM_W wide
static const int RS_ITEM_W      = 510;
static const int RS_ITEM_STEP   = 30;

struct RsCatDef {
    const char* key;     // its page P_<key>, its button B_<key>; without its "Rs": the label's key
    const char* label;   // English label (its page's name, and its button's; a sub-category's: 0)
    int parent;          // the category whose page has its button (-1: the REMASTER page's, one
                         // under another; else two in a row under that page's rows)
    const char* bkey;    // its button's label, when it is on a category's page: key, English (its
    const char* blabel;  // page's name: its parent's, " > ", this: SUBTITLES > FONT)
};
static const RsCatDef RS_CATS[] = {
    {"RsCatGameplay",     "GAMEPLAY", -1, 0, 0},
    {"RsCatSubtitles",    "SUBTITLES", -1, 0, 0},
    {"RsCatSubtitleFont", 0, 1, "FontButton", "FONT"},
    {"RsCatVideoFont",    0, 1, "VideoFontButton", "VIDEO FONT"},
    {"RsCatGraphics",     "GRAPHICS", -1, 0, 0},
    {"RsCatCamera",       "CAMERA", -1, 0, 0},
    {"RsCatColor",        "COLOR CORRECTION", -1, 0, 0},
};
static const int RS_CAT_N = (int)(sizeof RS_CATS / sizeof RS_CATS[0]);
static const int RS_PAGE_N = 1 + RS_CAT_N;     // 0: the REMASTER page; 1 + category: its page

// RS_HEADER: a label over the column of rows under it (col: one of three); RS_CELL: a slider in one
// of three columns (its label before it, its value after it); RS_HSLIDER: a slider in a half row
// (the colour page's left half: the right half its picture, settings_page.inc).
enum RsKind { RS_CHECK, RS_SLIDER, RS_LIST, RS_HEADER, RS_CELL, RS_HSLIDER, RS_KEY };
struct RsRowDef {
    const char* key;     // element names: L_<key>, L_<key>Value, B_<key> / S_<key> / B_<key> + Lst_<key> + Slider_<key>
    RsKind kind;
    const char* label;   // English label (the translations: Localization\Remastered.<lang>)
    int rangeMax;        // sliders: rangeMin..rangeMax; lists: items shown at once (4 at most with a
                         // scrollbar: its track is the game's FPS LIMIT list's, made for 4)
    int rangeMin;
    int cat;             // RS_CATS; -1: the REMASTER page itself (above the categories)
    int col;             // 0: the whole row / its left half (first third); 1, 2: the right half (second,
                         // third) of the row above
    const char* lkey;    // the label's key in Remastered.<lang>; 0: key without its "Rs"; "": none
};

static const RsRowDef RS_ROWS[] = {
    {"RsTextLanguage",     RS_LIST,   "TEXT LANGUAGE", 4, 0, -1, 0, 0},
    {"RsAudioLanguage",    RS_LIST,   "AUDIO LANGUAGE", 4, 0, -1, 0, 0},
    {"RsPyramidSize",      RS_LIST,   "PYRAMID SIZE", 5, 0, 4, 0, 0},
    {"RsReflections",      RS_LIST,   "REFLECTION QUALITY", 5, 0, 4, 0, "ReflectionQuality"},
    {"RsImprovedOcean",    RS_CHECK,  "IMPROVED OCEAN", 0, 0, 4, 0, 0},
    {"RsFootprints",       RS_LIST,   "FOOTPRINTS", 3, 0, 4, 0, 0},   // OFF, ON, ON WITH HEAT
    {"RsScreenshotKey",    RS_KEY,    "SCREENSHOT MODE KEY", 0, 0, -1, 0, 0},
    {"RsGogglesColor",     RS_LIST,   "GOGGLES LIGHT COLOR", 4, 0, 0, 0, 0},   // DEFAULT, CUSTOM, presets
    {"RsGogglesR",         RS_CELL,   "R", 255, 0, 0, 0, ""},    // (the goggle lights right of them:
    {"RsGogglesG",         RS_CELL,   "G", 255, 0, 0, 0, ""},    // settings_page.inc RsGogglesPreview)
    {"RsGogglesB",         RS_CELL,   "B", 255, 0, 0, 0, ""},
    {"RsIndicators",       RS_LIST,   "BLACKLIST INDICATORS", 3, 0, 0, 0, 0},
    {"RsShoulderLight",    RS_CHECK,  "REACTIVE SHOULDER LIGHT", 0, 0, 0, 0, 0},
    {"RsSkipPressKey",     RS_CHECK,  "SKIP PRESS ANY KEY", 0, 0, 0, 0, 0},
    {"RsDialogs",          RS_CHECK,  "SUBTITLES", 0, 0, 1, 0, 0},
    {"RsVideoDialogs",     RS_CHECK,  "VIDEO SUBTITLES", 0, 0, 1, 0, 0},
    {"RsEchelonComms",     RS_CHECK,  "ECHELON COMMS", 0, 0, 1, 0, 0},
    {"RsInterrogations",   RS_CHECK,  "INTERROGATIONS", 0, 0, 1, 0, 0},
    {"RsBarks",            RS_CHECK,  "NPC CALLOUTS", 0, 0, 1, 0, 0},
    {"RsOnlyNative",       RS_CHECK,  "NATIVE LANGUAGE LINES ONLY", 0, 0, 1, 0, 0},
    {"RsMinimalHud",       RS_CHECK,  "WITH MINIMAL HUD", 0, 0, 1, 0, 0},
    {"RsDialogFont",         RS_SLIDER, "TEXT SIZE", 80, 0, 2, 0, "TextSize"},
    {"RsDialogOutline",      RS_SLIDER, "OUTLINE WIDTH", 8, 0, 2, 0, "OutlineWidth"},
    {"RsDialogBold",         RS_CHECK,  "BOLD", 0, 0, 2, 0, "Bold"},
    {"RsHideSpeaker",        RS_CHECK,  "HIDE SPEAKER", 0, 0, 2, 1, 0},
    {"RsDialogColorHead",    RS_HEADER, "TEXT COLOR", 0, 0, 2, 0, "TextColor"},
    {"RsDialogOutlineHead",  RS_HEADER, "OUTLINE", 0, 0, 2, 1, "Outline"},
    {"RsDialogBackHead",     RS_HEADER, "BACKDROP", 0, 0, 2, 2, "Backdrop"},
    {"RsDialogR",            RS_CELL,   "R", 255, 0, 2, 0, ""},
    {"RsDialogOlR",          RS_CELL,   "R", 255, 0, 2, 1, ""},
    {"RsDialogBgR",          RS_CELL,   "R", 255, 0, 2, 2, ""},
    {"RsDialogG",            RS_CELL,   "G", 255, 0, 2, 0, ""},
    {"RsDialogOlG",          RS_CELL,   "G", 255, 0, 2, 1, ""},
    {"RsDialogBgG",          RS_CELL,   "G", 255, 0, 2, 2, ""},
    {"RsDialogB",            RS_CELL,   "B", 255, 0, 2, 0, ""},
    {"RsDialogOlB",          RS_CELL,   "B", 255, 0, 2, 1, ""},
    {"RsDialogBgB",          RS_CELL,   "B", 255, 0, 2, 2, ""},
    {"RsDialogA",            RS_CELL,   "A", 255, 0, 2, 0, ""},
    {"RsDialogOlA",          RS_CELL,   "A", 255, 0, 2, 1, ""},
    {"RsDialogBgA",          RS_CELL,   "A", 255, 0, 2, 2, ""},
    {"RsVideoFont",         RS_SLIDER, "TEXT SIZE", 80, 0, 3, 0, "TextSize"},
    {"RsVideoOutline",      RS_SLIDER, "OUTLINE WIDTH", 8, 0, 3, 0, "OutlineWidth"},
    {"RsVideoBold",         RS_CHECK,  "BOLD", 0, 0, 3, 0, "Bold"},
    {"RsVideoColorHead",    RS_HEADER, "TEXT COLOR", 0, 0, 3, 0, "TextColor"},
    {"RsVideoOutlineHead",  RS_HEADER, "OUTLINE", 0, 0, 3, 1, "Outline"},
    {"RsVideoBackHead",     RS_HEADER, "BACKDROP", 0, 0, 3, 2, "Backdrop"},
    {"RsVideoR",            RS_CELL,   "R", 255, 0, 3, 0, ""},
    {"RsVideoOlR",          RS_CELL,   "R", 255, 0, 3, 1, ""},
    {"RsVideoBgR",          RS_CELL,   "R", 255, 0, 3, 2, ""},
    {"RsVideoG",            RS_CELL,   "G", 255, 0, 3, 0, ""},
    {"RsVideoOlG",          RS_CELL,   "G", 255, 0, 3, 1, ""},
    {"RsVideoBgG",          RS_CELL,   "G", 255, 0, 3, 2, ""},
    {"RsVideoB",            RS_CELL,   "B", 255, 0, 3, 0, ""},
    {"RsVideoOlB",          RS_CELL,   "B", 255, 0, 3, 1, ""},
    {"RsVideoBgB",          RS_CELL,   "B", 255, 0, 3, 2, ""},
    {"RsVideoA",            RS_CELL,   "A", 255, 0, 3, 0, ""},
    {"RsVideoOlA",          RS_CELL,   "A", 255, 0, 3, 1, ""},
    {"RsVideoBgA",          RS_CELL,   "A", 255, 0, 3, 2, ""},
    {"RsFieldOfView",      RS_SLIDER, "FIELD OF VIEW", 120, 70, 5, 0, 0},
    {"RsDofStrength",      RS_SLIDER, "DEPTH OF FIELD STRENGTH", 40, 1, 5, 0, 0},
    {"RsDofFocusTime",     RS_SLIDER, "DOF FOCUS TIME (MS)", 100, 0, 5, 0, 0},           // (x 10 ms)
    {"RsDofFirstPerson",   RS_CHECK,  "FPP DOF", 0, 0, 5, 0, 0},
    {"RsDofFppMult",       RS_HSLIDER, "MULTIPLIER", 20, 1, 5, 1, 0},                     // (x 0.1)
    {"RsDofAiming",        RS_CHECK,  "DOF WHILE AIMING", 0, 0, 5, 0, 0},
    {"RsDofCameras",       RS_CHECK,  "DOF IN CAMERA VIEWS", 0, 0, 5, 0, 0},
    {"RsFishEye",          RS_CHECK,  "NO FISH-EYE VISION", 0, 0, 5, 0, 0},
    {"RsCargoSway",        RS_CHECK,  "NO CARGO SHIP SWAY", 0, 0, 5, 0, 0},
    {"RsShotExposure",     RS_HSLIDER, "EXPOSURE", 40, 0, 6, 0, 0},      // (the screenshot mode's labels)
    {"RsGamma",            RS_HSLIDER, "GAMMA", 20, 0, 6, 0, 0},
    {"RsShotContrast",     RS_HSLIDER, "CONTRAST", 150, 50, 6, 0, 0},
    {"RsShotSaturation",   RS_HSLIDER, "SATURATION", 200, 0, 6, 0, 0},
    {"RsShotTemperature",  RS_HSLIDER, "TEMPERATURE", 200, 0, 6, 0, 0},
};
static const int RS_ROW_N = (int)(sizeof RS_ROWS / sizeof RS_ROWS[0]);

static bool RsIsList(RsKind k) { return k == RS_LIST; }
static bool RsIsSlider(RsKind k) { return k == RS_SLIDER || k == RS_CELL || k == RS_HSLIDER; }

// A row's height (the rows of its other columns: none of their own; the tallest of them its).
static int RsKindHeight(RsKind k) {
    switch (k) {
        case RS_SLIDER: case RS_HSLIDER: return 40;
        case RS_HEADER: case RS_CELL: return 24;
        default: return 28;
    }
}
static int RsRowHeight(int row) {
    if (RS_ROWS[row].col) return 0;
    int h = RsKindHeight(RS_ROWS[row].kind);
    for (int i = row + 1; i < (int)(sizeof RS_ROWS / sizeof RS_ROWS[0]) && RS_ROWS[i].col; i++)
        if (RsKindHeight(RS_ROWS[i].kind) > h) h = RsKindHeight(RS_ROWS[i].kind);
    return h;
}

// What a row's elements take of its height.
static int RsRowContent(int row) {
    switch (RS_ROWS[row].kind) {
        case RS_SLIDER: case RS_HSLIDER: return 36;
        case RS_CHECK: case RS_HEADER: return 24;
        case RS_CELL: return 20;
        default: return 28;
    }
}

// A page's content (rows, buttons of its categories, a subtitle font page's preview under them) is
// in the middle of its room, in a darker panel around it (as the DISPLAY tab's): the room from the
// tab rows down to the SAVE row's line (the REMASTER page) or to the BACK row's (a category's page,
// BACK where the DISPLAY tab has ADVANCED). The content: from the first row's text (3 under its
// top) to the last row's elements' / button's bottom (18 under its top) and the preview's room.
static const int RS_MAIN_BOTTOM = 419;   // the SAVE row's line
static const int RS_BAR_TOP     = 400;   // a category page's BACK row's line
static const int RS_PANEL_PAD   = 6;     // the panel around the content
static const int RS_PREVIEW_H   = 44;    // a subtitle font page's preview (settings_page.inc)

static bool RsHasPreview(int cat) {
    return cat >= 0 && (!strcmp(RS_CATS[cat].key, "RsCatSubtitleFont") || !strcmp(RS_CATS[cat].key, "RsCatVideoFont"));
}

// The content's height (its top: the first row's top + 3).
static int RsContentHeight(int cat) {
    int y = 0, top = 0, bottom = 0, buttons = 0;
    for (int i = 0; i < (int)(sizeof RS_ROWS / sizeof RS_ROWS[0]); i++) {
        if (RS_ROWS[i].cat != cat) continue;
        if (!RS_ROWS[i].col) top = y;
        if (top + RsRowContent(i) > bottom) bottom = top + RsRowContent(i);
        y += RsRowHeight(i);
    }
    for (int c = 0; c < (int)(sizeof RS_CATS / sizeof RS_CATS[0]); c++) buttons += RS_CATS[c].parent == cat;
    if (buttons) {
        const int rows = cat < 0 ? buttons : (buttons + 1) / 2;
        if (y + 4 + (rows - 1) * RS_ITEM_STEP + 18 > bottom) bottom = y + 4 + (rows - 1) * RS_ITEM_STEP + 18;
    }
    if (RsHasPreview(cat)) bottom += RS_PREVIEW_H;
    return bottom - 3;
}

static int RsRoomBottom(int cat) { return cat < 0 ? RS_MAIN_BOTTOM : RS_BAR_TOP; }

// Above the panel, every page has room for a line (the REMASTER page's version, a category's name):
// a page whose content leaves less there has it lower (as far as its room goes).
static const int RS_HEAD_ROOM = 24;

static int RsRowsTop(int cat) {
    const int top = (g_rsContentY + RsRoomBottom(cat) - RsContentHeight(cat)) / 2 - 3;
    const int least = g_rsContentY + RS_HEAD_ROOM + RS_PANEL_PAD - 3;                      // (the panel's top)
    const int most = RsRoomBottom(cat) - 1 - RS_PANEL_PAD - RsContentHeight(cat) - 3;      // (its bottom)
    return top >= least ? top : least < most ? least : most;
}

// A page's darker panel and its lines (black, stroke10 / stroke1 above / under it) from top to
// bottom; they open from its middle.
static void RsSetPanel(MgNode& page, int panelTop, int panelBottom) {
    const int mid = (panelTop + panelBottom) / 2;
    for (const char* name : {"black", "stroke10", "stroke1"})
        if (MgNode* n = MgChild(page, name)) {
            std::vector<MgNode*> ks = MgKeyframes(*n);
            if (ks.empty()) continue;
            MgSet(*ks.front(), "TOP", std::to_string(mid));
            MgSet(*ks.front(), "BOTTOM", std::to_string(mid + 1));
            const int t0 = name[0] == 'b' ? panelTop : !strcmp(name, "stroke10") ? panelTop - 1 : panelBottom;
            const int t1 = name[0] == 'b' ? panelBottom : t0 + 1;
            MgSet(*ks.back(), "TOP", std::to_string(t0));
            MgSet(*ks.back(), "BOTTOM", std::to_string(t1));
        }
}

// Enhanced's ENHANCED page as ours: its rows (checkboxes, 32 apart: a label 4 under each row's top)
// in the middle of its room (the tab rows down to the SAVE row's line), its panel sized to them.
static void RsCenterEnhanced(MgNode& page) {
    std::vector<MgNode*> kids = MgChildren(page);
    int first = 10000, last = -1;
    for (MgNode* k : kids) {
        const std::string name = MgVal(*k, "NAME");
        int top;
        if (k->tag != "TEXT" || name == "L_Title" || (name.size() > 5 && !name.compare(name.size() - 5, 5, "Value")) ||
            !MgTop(*k, top) || top < RS_CONTENT_Y || top >= RS_MAIN_BOTTOM)
            continue;
        if (top < first) first = top;
        if (top > last) last = top;
    }
    if (last < 0) return;
    const int t0 = first - 4;                             // the first row's top
    const int h = last - first + 24 - 3;                  // (RsContentHeight: the last row's 24, a check row's)
    const int rowsTop = (RS_CONTENT_Y + RS_MAIN_BOTTOM - h) / 2 - 3;
    const int dy = rowsTop - t0;
    for (MgNode* k : kids) {
        const std::string name = MgVal(*k, "NAME");
        int top;
        if (name == "L_Title" || !MgTop(*k, top) || top < RS_CONTENT_Y || top >= RS_MAIN_BOTTOM) continue;
        if (k->tag == "TEXT" || k->tag == "CHECKBOXINST" || k->tag == "LIST" || k->tag == "SLIDER" ||
            (k->tag == "BUTTONINST" && name != "B_Save" && name != "B_Reset"))
            MgMove(*k, 0, dy);
    }
    RsSetPanel(page, rowsTop + 3 - RS_PANEL_PAD, rowsTop + 3 + h + RS_PANEL_PAD);
}

// The panel's top and bottom on a page (cat -1: the REMASTER page).
static void RsPanel(int cat, int& top, int& bottom) {
    top = RsRowsTop(cat) + 3 - RS_PANEL_PAD;
    bottom = RsRowsTop(cat) + 3 + RsContentHeight(cat) + RS_PANEL_PAD;
}

// A subtitle font page's preview: its room's top and bottom (under the rows, down to the panel's
// bottom).
static void RsPreviewRoom(int cat, int& top, int& bottom) {
    bottom = RsRowsTop(cat) + 3 + RsContentHeight(cat);
    top = bottom - RS_PREVIEW_H;
    bottom += RS_PANEL_PAD;
}

// The row's top on its page (a right column's: its row's).
static int RsRowTop(int row) {
    int y = RsRowsTop(RS_ROWS[row].cat), top = y;
    for (int i = 0; i <= row; i++) {
        if (RS_ROWS[i].cat != RS_ROWS[row].cat) continue;
        if (!RS_ROWS[i].col) top = y;
        y += RsRowHeight(i);
    }
    return top;
}

// The bottom of a page's rows (cat -1: the REMASTER page's).
static int RsRowsEnd(int cat) {
    int y = RsRowsTop(cat);
    for (int i = 0; i < (int)(sizeof RS_ROWS / sizeof RS_ROWS[0]); i++)
        if (RS_ROWS[i].cat == cat) y += RsRowHeight(i);
    return y;
}

// A category's button: on the REMASTER page under its rows, one under another; on a category's
// page under its rows, two in a row (half wide).
static const int RS_HALF_W = 255;   // a column of a row split in two
static const int RS_ITEM_HALF_W = RS_HALF_W - 5;
static void RsCatPlace(int c, int& x, int& y) {
    const int parent = RS_CATS[c].parent;
    int n = 0;
    for (int i = 0; i < c; i++) n += RS_CATS[i].parent == parent;
    x = RS_ITEM_X + (parent < 0 ? 0 : (n & 1) * RS_HALF_W);
    y = RsRowsEnd(parent) + 4 + (parent < 0 ? n : n / 2) * RS_ITEM_STEP;
}

static std::string RsName(const char* prefix, const char* key, const char* suffix = "") {
    return std::string(prefix) + key + suffix;
}

static std::string RsPageName(int page) {
    return page ? RsName("P_", RS_CATS[page - 1].key) : std::string("P_RemasteredSettings");
}

// The focusable control of a row ("": none).
static std::string RsControl(int row) {
    if (RS_ROWS[row].kind == RS_HEADER) return "";
    return RsName(RsIsSlider(RS_ROWS[row].kind) ? "S_" : "B_", RS_ROWS[row].key);
}

// The COLOR CORRECTION page's picture (settings_page.inc RsColorPreview): the right half, from its
// first half row's slider down (16 : 9); under it its view between two arrows.
static const char* const RS_PICTURE_CAT = "RsCatColor";
static const int RS_PIC_L = 311, RS_PIC_R = 566;

// The picture's top and bottom on its page (cat: its category): the picture and its arrows' row
// under it in the middle of the half rows' height; false: no half rows there.
static const int RS_PIC_ARROWS = 8 + 9;    // the picture's bottom to its arrows' bottom (as drawn)
static bool RsPictureRect(int cat, int& top, int& bottom) {
    int first = -1, last = -1;
    for (int i = 0; i < (int)(sizeof RS_ROWS / sizeof RS_ROWS[0]); i++)
        if (RS_ROWS[i].cat == cat && RS_ROWS[i].kind == RS_HSLIDER) {
            if (first < 0) first = RsRowTop(i) + 8;               // (its label's letters' top)
            last = RsRowTop(i) + 34;                              // (its track's bottom)
        }
    if (first < 0) return false;
    const int height = (RS_PIC_R - RS_PIC_L) * 9 / 16;
    top = (first + last - height - RS_PIC_ARROWS) / 2;
    bottom = top + height;
    return true;
}

// A row's elements: TEXT (rect: left, top, right, bottom) or placed (x, y); popups: the dropdown's
// list and its scrollbar.
enum RsElemRole { RS_E_LABEL, RS_E_VALUE, RS_E_CONTROL, RS_E_POPUP };
struct RsElem { std::string name; RsElemRole role; bool rect; int v[4]; };

static const int RS_THIRD_W  = 179;   // a column of a row split in three (its cells 152 wide: the three
                                      // from the rows' left edge to their right one, 27 apart)
static const int RS_TRACK_W  = 74;    // a grid cell's slider track (the whole row's: 475)
static const int RS_HTRACK_W = 210;   // a half row's slider track
static const int RS_CELL_W   = RS_TRACK_W + 92;   // a grid cell: its label, track and value

// The GAMEPLAY page's goggles light colour: its R, G, B cells and the goggle lights' picture right
// of them (settings_page.inc RsGogglesPreview), in the middle of the row together.
static const int RS_GOGGLES_PIC_W = 150, RS_GOGGLES_GAP = 24;
static const int RS_GOGGLES_X = 56 + (510 - (RS_CELL_W + RS_GOGGLES_GAP + RS_GOGGLES_PIC_W)) / 2;
static bool RsIsGogglesCell(int row) {
    return RS_ROWS[row].kind == RS_CELL && !strncmp(RS_ROWS[row].key, "RsGoggles", 9);
}

static void RsRowElems(int row, std::vector<RsElem>& out) {
    const RsRowDef& r = RS_ROWS[row];
    const int t = RsRowTop(row);
    const bool thirds = r.kind == RS_CELL || r.kind == RS_HEADER;
    const int x0 = RsIsGogglesCell(row) ? RS_GOGGLES_X : 56 + r.col * (thirds ? RS_THIRD_W : RS_HALF_W);
    const bool half = r.col || (row + 1 < RS_ROW_N && RS_ROWS[row + 1].col);
    if (r.kind == RS_CHECK) {
        const int vx = half ? x0 + RS_HALF_W - 33 : RS_VALUE_X;    // (the right column's: RS_VALUE_X)
        out.push_back({RsName("L_", r.key), RS_E_LABEL, true, {x0, t + 4, vx - 44, t + 24}});
        out.push_back({RsName("L_", r.key, "Value"), RS_E_VALUE, true, {vx, t + 7, vx + 26, t + 28}});
        out.push_back({RsName("B_", r.key), RS_E_CONTROL, false, {vx - 30, t + 11, 0, 0}});
    } else if (r.kind == RS_SLIDER) {
        out.push_back({RsName("L_", r.key), RS_E_LABEL, true, {56, t + 3, 500, t + 23}});
        out.push_back({RsName("L_", r.key, "Value"), RS_E_VALUE, true, {530, t + 5, 566, t + 25}});
        out.push_back({RsName("S_", r.key), RS_E_CONTROL, false, {54, t + 24, 0, 0}});
    } else if (r.kind == RS_HSLIDER) {
        out.push_back({RsName("L_", r.key), RS_E_LABEL, true, {x0, t + 3, x0 + 198, t + 23}});
        out.push_back({RsName("L_", r.key, "Value"), RS_E_VALUE, true, {x0 + 202, t + 5, x0 + 238, t + 25}});
        out.push_back({RsName("S_", r.key), RS_E_CONTROL, false, {x0 - 2, t + 24, 0, 0}});
    } else if (r.kind == RS_CELL) {               // R [<=====>] 255
        out.push_back({RsName("L_", r.key), RS_E_LABEL, true, {x0, t + 1, x0 + 18, t + 21}});
        out.push_back({RsName("S_", r.key), RS_E_CONTROL, false, {x0 + 18, t + 5, 0, 0}});
        out.push_back({RsName("L_", r.key, "Value"), RS_E_VALUE, true, {x0 + RS_TRACK_W + 56, t + 1,
                                                                          x0 + RS_TRACK_W + 92, t + 21}});
    } else if (r.kind == RS_HEADER) {
        out.push_back({RsName("L_", r.key), RS_E_LABEL, true, {x0, t + 4, x0 + RS_THIRD_W - 5 < 566 ? x0 + RS_THIRD_W - 5 : 566, t + 24}});
    } else if (r.kind == RS_KEY) {                // LABEL    [ F2 ]  (a key binding, the controls page's cell)
        out.push_back({RsName("L_", r.key), RS_E_LABEL, true, {56, t + 4, RS_LIST_X - 10, t + 24}});
        out.push_back({RsName("B_", r.key), RS_E_CONTROL, false, {RS_LIST_X, t + 6, 0, 0}});
    } else {
        out.push_back({RsName("L_", r.key), RS_E_LABEL, true, {56, t + 4, RS_LIST_X - 10, t + 24}});
        out.push_back({RsName("B_", r.key), RS_E_CONTROL, false, {RS_LIST_X, t + 5, 0, 0}});
        out.push_back({RsName("Lst_", r.key), RS_E_POPUP, false, {RS_LIST_X, t + 23, 0, 0}});
        out.push_back({RsName("Slider_", r.key), RS_E_POPUP, false, {RS_LIST_X + RS_LIST_W - 15, t + 24, 0, 0}});
    }
}

// The settings pages carrying the tab rows.
static const char* const RS_TAB_PAGES[] = {"P_DisplaySettings", "P_DisplayAdvanced", "P_SoundSettings",
                                           "P_EnhancedSettings", "P_Controls_keyboard", "P_Controls_joystick"};

// A stroke (1 px line) like the page's own lines under the tabs.
static MgNode RsStroke(const MgNode& tmpl, const char* name, int l, int t, int r, int b) {
    MgNode n = tmpl;
    MgRename(n, name);
    MgRect(n, l, t, r, b);
    return n;
}

// Second tab row on a settings page: ENHANCED there (a button, or the pressed tab), REMASTER
// after it (a button, or the pressed tab on our own page), lines; content below moved down.
static bool RsSecondRow(MgNode& page, MgNode* remasteredButton, const char* pressedLabel) {
    std::vector<MgNode*> kids = MgChildren(page);
    // content reaching into the second row moves down below it
    int minTop = 10000;
    for (MgNode* k : kids) {
        const std::string name = MgVal(*k, "NAME");
        int top;
        if (!MgTop(*k, top) || top <= RS_ROW2_Y - 1 || top >= RS_CONTENT_END) continue;
        if (name == "black" || name == "Green" || name.compare(0, 6, "stroke") == 0) continue;
        if (top < minTop) minTop = top;
    }
    const int dy = minTop < RS_CONTENT_Y ? RS_CONTENT_Y - minTop : 0;
    if (dy)
        for (MgNode* k : kids) {
            const std::string name = MgVal(*k, "NAME");
            int top;
            if (!MgTop(*k, top) || top <= RS_ROW2_Y - 1 || top >= RS_CONTENT_END) continue;
            if (name == "Green" || name == "stroke2" || name == "stroke3" || name == "stroke4" ||
                name == "stroke_tab3" || name == "A_back" || name == "PH_Video")
                continue;
            MgMove(*k, 0, dy);
        }
    MgNode* stroke = MgChild(page, "stroke2");               // line under the first row
    if (!stroke) return false;
    const MgNode line = *stroke;
    if (MgNode* enh = MgChild(page, "B_Enhanced")) MgPlace(*enh, RS_TAB_X2[0], RS_ROW2_Y);
    if (MgNode* pressed = MgChild(page, "A_PressBouton")) {
        int x, y;
        if (pressedLabel && MgOrigin(*pressed, x, y) && y < RS_ROW2_Y) {   // (the joystick page's is its Advanced)
            MgPlace(*pressed, pressedLabel[0] == 'E' ? RS_TAB_X2[0] : RS_TAB_X2[1], RS_ROW2_Y);
            MgSet(*pressed, "LABEL", pressedLabel);
        }
    }
    if (remasteredButton) MgAdd(page, *remasteredButton);
    const int l = RS_TAB_X2[0] - 2, m = RS_TAB_X2[1] - 2, r = RS_TAB_X2[1] + RS_TAB_W + 1;
    MgAdd(page, RsStroke(line, "stroke_row2", 52, RS_ROW2_BOTTOM, 587, RS_ROW2_BOTTOM + 1));
    MgAdd(page, RsStroke(line, "stroke_row2a", l, RS_ROW2_Y, l + 1, RS_ROW2_BOTTOM));
    MgAdd(page, RsStroke(line, "stroke_row2b", m, RS_ROW2_Y, m + 1, RS_ROW2_BOTTOM));
    MgAdd(page, RsStroke(line, "stroke_row2c", r, RS_ROW2_Y, r + 1, RS_ROW2_BOTTOM));
    MgRecount(page);
    return true;
}

// The tab buttons and the pressed tab made wide (wideTab / widePress, copies of B_TabItem /
// A_TabPress), the first row's three spread over the page, its lines between them moved.
static void RsWideTabs(MgNode& page, unsigned tab, unsigned press, unsigned wideTab, unsigned widePress) {
    for (MgNode* k : MgChildren(page)) {
        const std::string name = MgVal(*k, "NAME");
        int x, y;
        if (k->tag == "BUTTONINST" && MgLink(*k) == tab) {
            MgSetLink(*k, wideTab);
            if (name == "B_Display") MgPlace(*k, RS_TAB_X1[0], 57);
            else if (name == "B_Controls") MgPlace(*k, RS_TAB_X1[1], 57);
            else if (name == "B_Sounds") MgPlace(*k, RS_TAB_X1[2], 57);
            else if (name == "B_Enhanced") MgPlace(*k, RS_TAB_X2[0], RS_ROW2_Y);
            else if (name == "B_Remastered") MgPlace(*k, RS_TAB_X2[1], RS_ROW2_Y);
        } else if (k->tag == "AREAINST" && MgLink(*k) == press && MgOrigin(*k, x, y)) {
            MgSetLink(*k, widePress);
            const int i = x == 52 ? 0 : x == 186 ? 1 : x == 320 ? 2 : -1;
            if (y == 57 && i >= 0) MgPlace(*k, RS_TAB_X1[i], 57);
            else if (y == RS_ROW2_Y && i >= 0 && i < 2) MgPlace(*k, RS_TAB_X2[i], RS_ROW2_Y);
        } else if (k->tag == "IMAGE" && (name == "stroke3" || name == "stroke4") && MgOrigin(*k, x, y) && y == 57) {
            const int at = RS_TAB_X1[name == "stroke3" ? 1 : 2] - 2;
            MgRect(*k, at, 57, at + 1, 75);
        }
    }
    MgRemove(page, "stroke_tab3");                          // (Enhanced's fourth tab's line)
    MgRecount(page);
}

// A copy of a Button / Area made wider: what sits on its right half moves right with its edge.
static MgNode RsWiden(const MgNode& n, const char* name, int extra) {
    MgNode w = n;
    MgRename(w, name);
    if (MgNode* c = MgGet(w, "CHILDREN"))
        for (MgNode& k : c->kids)
            for (MgNode* f : MgKeyframes(k))
                for (const char* side : {"LEFT", "RIGHT"})
                    if (MgNode* v = MgGet(*f, side)) {
                        const int x = atoi(v->val.c_str());
                        if (x > 64) v->val = std::to_string(x + extra);
                    }
    return w;
}

static MgNode* RsFindPage(MgNode& pkg, const char* name) {
    for (MgNode* k : MgChildren(pkg))
        if (k->tag == "Page" && MgVal(*k, "NAME") == name) return k;
    return 0;
}

static MgNode* RsFindTop(MgNode& pkg, const char* tag, const char* name) {
    for (MgNode* k : MgChildren(pkg))
        if (k->tag == tag && MgVal(*k, "NAME") == name) return k;
    return 0;
}

// The row's elements made from the templates.
struct RsTemplates {
    MgNode checkLabel, checkValue, check;               // Enhanced page: L_SkipIntro, L_SkipIntroValue, B_SkipIntro
    MgNode sliderLabel, slider, sliderValue;            // Sounds page: L_Music, S_Music, L_MusicValue
    MgNode listLabel, listButton, list, listSlider;     // Display page: L_FPSLimit, B_FPSLimit, Lst_FPSLimit, Slider_FPSLimit
    MgNode catchAll;                                    // Display page: B_EmptyCatchAllButton
    MgNode item;                                        // Sounds page: B_VoiceOptions, wide, opening a page
    MgNode keyCell;                                     // a key binding: the dropdown's button on B_RsKeyCell
};

static void RsAddRow(MgNode& page, const RsTemplates& t, int row, std::vector<MgNode>& popups) {
    const RsRowDef& r = RS_ROWS[row];
    std::vector<RsElem> els;
    RsRowElems(row, els);
    for (const RsElem& e : els) {
        const MgNode* tmpl = 0;
        if (r.kind == RS_CHECK) tmpl = e.role == RS_E_LABEL ? &t.checkLabel : e.role == RS_E_VALUE ? &t.checkValue : &t.check;
        else if (RsIsSlider(r.kind)) tmpl = e.role == RS_E_LABEL ? &t.sliderLabel : e.role == RS_E_VALUE ? &t.sliderValue : &t.slider;
        else if (r.kind == RS_HEADER) tmpl = &t.checkLabel;
        else if (r.kind == RS_KEY) tmpl = e.role == RS_E_LABEL ? &t.listLabel : &t.keyCell;
        else tmpl = e.role == RS_E_LABEL ? &t.listLabel : e.role == RS_E_CONTROL ? &t.listButton
                    : e.name[1] == 's' ? &t.list : &t.listSlider;
        MgNode n = *tmpl;
        MgRename(n, e.name);
        if (e.rect) MgRect(n, e.v[0], e.v[1], e.v[2], e.v[3]);
        else MgPos(n, e.v[0], e.v[1]);
        if (e.role == RS_E_LABEL) MgSet(n, "STRING", r.label);
        if (RsIsSlider(r.kind) && e.role == RS_E_CONTROL) {
            MgSet(n, "RANGEMIN", std::to_string(r.rangeMin));
            MgSet(n, "RANGEMAX", std::to_string(r.rangeMax));
            if (r.kind == RS_CELL || r.kind == RS_HSLIDER)       // its narrow track
                if (MgNode* track = MgGet(n, "TRACKLINK"))
                    MgSet(*track, "AREA", std::to_string(MgCrc(r.kind == RS_CELL ? "A_RsTrackNarrow" : "A_RsTrackHalf")));
        }
        if (e.role == RS_E_POPUP && e.name[1] == 's') {           // the list: its rows, its scrollbar
            MgSet(n, "BUTTONCOUNT", std::to_string(r.rangeMax));
            MgSet(n, "SLIDERLINK", std::to_string(MgCrc(RsName("Slider_", r.key).c_str())));
        }
        if (e.role == RS_E_POPUP) popups.push_back(n);            // (drawn over the rows: added last)
        else MgAdd(page, n);
    }
}

// A category's wide button at x, y, opening its page; half: half as wide.
static MgNode RsItem(const RsTemplates& t, const std::string& name, const char* label, int x, int y, unsigned page,
                     bool half = false) {
    MgNode n = t.item;
    MgRename(n, name);
    MgSet(n, "LABEL", label);
    MgPos(n, x, y);
    MgTabTarget(n, page);
    if (half) MgSetLink(n, MgCrc("B_RsItemHalf"));
    return n;
}

// Keyboard / pad order: the controls top to bottom; above the first the tabs (each tab's DOWN
// leads to the first), below the last SAVE / DEFAULT.
static void RsLinkChain(MgNode& page, const std::vector<std::string>& names, unsigned tabUp) {
    std::vector<std::pair<unsigned, MgNode*>> items;
    for (const std::string& name : names)
        if (MgNode* n = MgChild(page, name.c_str())) items.push_back({MgCrc(name.c_str()), n});
    if (items.empty()) return;
    MgNode* save = MgChild(page, "B_Save");
    const unsigned saveId = save ? (unsigned)strtoul(MgVal(*save, "ID").c_str(), 0, 10) : 0;
    for (size_t i = 0; i < items.size(); i++)
        MgNeighbors(*items[i].second, i ? items[i - 1].first : tabUp, i + 1 < items.size() ? items[i + 1].first : saveId, 0, 0);
    for (const char* bottom : {"B_Save", "B_Reset"})
        if (MgNode* b = MgChild(page, bottom))
            if (MgNode* nb = MgGet(*b, "NEIGHBORS")) MgSet(*nb, "UP", std::to_string(items.back().first));
    for (const char* tab : {"B_Display", "B_Controls", "B_Sounds", "B_Enhanced", "B_Remastered"})
        if (MgNode* n = MgChild(page, tab))
            if (MgNode* nb = MgGet(*n, "NEIGHBORS")) MgSet(*nb, "DOWN", std::to_string(items[0].first));
}

// A text (a slider's value's) centred in its rectangle.
static MgNode RsCentredText(const MgNode& from, const char* name, int left, int top, int right, int bottom,
                            const char* text) {
    MgNode label = from;
    MgRename(label, name);
    MgRect(label, left, top, right, bottom);
    MgSet(label, "STRING", text);
    for (size_t i = 0; i < label.kids.size(); i++)        // (after its font)
        if (label.kids[i].tag == "FONTLINK") {
            MgNode a;
            a.tag = "ALIGNMENT";
            a.val = "CENTER";
            a.leaf = true;
            label.kids.insert(label.kids.begin() + i + 1, a);
            break;
        }
    return label;
}

// in: Enhanced's options_PC.mgm (stock: remaster/res/options_PC.mgm); out: with the second tab row
// (stock: none), P_RemasteredSettings and the categories' pages (stock: Enhanced's page, the
// templates', gone). false: not the expected menu (out untouched).
static bool RsBuildOptionsMenu(const std::string& in, std::string& out, std::string& why, bool stock = false) {
    g_rsContentY = stock ? RS_CONTENT_Y1 : RS_CONTENT_Y;
    MgNode root;
    if (!MgParse(in, root)) { why = "not readable"; return false; }
    MgNode* pkg = MgGet(root, "PACKAGE");
    if (!pkg) { why = "no PACKAGE"; return false; }
    MgNode* enhanced = RsFindPage(*pkg, "P_EnhancedSettings");
    MgNode* display = RsFindPage(*pkg, "P_DisplaySettings");
    MgNode* sounds = RsFindPage(*pkg, "P_SoundSettings");
    if (!enhanced || !display || !sounds) { why = "settings pages missing"; return false; }
    if (RsFindPage(*pkg, "P_RemasteredSettings")) { why = "already there"; return false; }
    for (int p = 0; p < RS_PAGE_N; p++) {
        int top, bottom;
        RsPanel(p - 1, top, bottom);
        if (top < g_rsContentY + 1 || bottom > RsRoomBottom(p - 1) - 1) { why = "no room on " + RsPageName(p); return false; }
    }
    RsTemplates t;
    const char* need[] = {"L_SkipIntro", "L_SkipIntroValue", "B_SkipIntro"};
    enum { N = 22 };
    MgNode* const dd = stock ? enhanced : display;         // (stock: the templates on Enhanced's page)
    MgNode* const ss = stock ? enhanced : sounds;
    MgNode* src[N] = {MgChild(*enhanced, need[0]), MgChild(*enhanced, need[1]), MgChild(*enhanced, need[2]),
                      MgChild(*sounds, "L_Music"), MgChild(*sounds, "S_Music"), MgChild(*sounds, "L_MusicValue"),
                      MgChild(*dd, "L_FPSLimit"), MgChild(*dd, "B_FPSLimit"),
                      MgChild(*dd, "Lst_FPSLimit"), MgChild(*dd, "Slider_FPSLimit"),
                      MgChild(*display, "B_EmptyCatchAllButton"), MgChild(*sounds, stock ? "B_Remastered" : "B_Enhanced"),
                      RsFindTop(*pkg, "Area", "A_surface"), MgChild(*ss, "B_VoiceOptions"), MgChild(*display, "B_Advanced"),
                      RsFindTop(*pkg, "Button", "B_TabItem"), RsFindTop(*pkg, "Area", "A_TabPress"),
                      RsFindTop(*pkg, "Button", "B_MainItem7"),
                      RsFindTop(*pkg, "Button", "B_common"), RsFindTop(*pkg, "Button", "B_common2"),
                      RsFindTop(*pkg, "Area", "A_DropDownHeaderFooter"),
                      RsFindTop(*pkg, "Button", "B_controls_itemA")};
    for (int i = 0; i < N; i++)
        if (!src[i]) { why = "template " + std::to_string(i) + " missing"; return false; }
    if (!MgGet(*src[14], "EVENTHANDLERS")) { why = "ADVANCED opens no page"; return false; }
    t.checkLabel = *src[0]; t.checkValue = *src[1]; t.check = *src[2];
    t.sliderLabel = *src[3]; t.slider = *src[4]; t.sliderValue = *src[5];
    t.listLabel = *src[6]; t.listButton = *src[7]; t.list = *src[8]; t.listSlider = *src[9];
    // the dropdowns narrower (RS_LIST_W): their button, list rows and list edges (made narrower
    // copies of the game's), room for the labels on their left
    MgNode listButtonNarrow = RsWiden(*src[18], "B_RsList", RS_LIST_W - 275);
    MgNode listItemNarrow = RsWiden(*src[19], "B_RsListItem", RS_LIST_W - 275);
    MgNode listEdgeNarrow = RsWiden(*src[20], "A_RsListEdge", RS_LIST_W - 275);
    MgSetLink(t.listButton, MgCrc("B_RsList"));
    if (MgNode* l = MgGet(t.list, "ITEMLINK")) MgSet(*l, "AREA", std::to_string(MgCrc("B_RsListItem")));
    for (const char* edge : {"HEADERLINK", "FOOTERLINK"})
        if (MgNode* l = MgGet(t.list, edge)) MgSet(*l, "AREA", std::to_string(MgCrc("A_RsListEdge")));
    t.catchAll = *src[10];
    // a key binding: the controls page's key cell (its text in the middle), as wide as a dropdown
    MgNode keyCell = RsWiden(*src[21], "B_RsKeyCell", RS_LIST_W - 170);
    t.keyCell = *src[7];
    MgSetLink(t.keyCell, MgCrc("B_RsKeyCell"));
    // the wide button: VOICE OPTIONS' (its template made wide), opening a page as ADVANCED does
    MgNode wideItem = RsWiden(*src[17], "B_RsItemWide", RS_ITEM_W - 229);
    MgNode halfItem = RsWiden(*src[17], "B_RsItemHalf", RS_ITEM_HALF_W - 229);
    t.item = *src[13];
    MgSetLink(t.item, MgCrc("B_RsItemWide"));
    if (MgNode* eh = MgGet(t.item, "EVENTHANDLERS")) *eh = *MgGet(*src[14], "EVENTHANDLERS");
    else t.item.kids.push_back(*MgGet(*src[14], "EVENTHANDLERS"));
    MgNode enhancedTab = *src[11];                         // a page's ENHANCED tab button (before it moves)
    MgNode frame = *enhanced;                              // our pages, before Enhanced's changes
    const unsigned mainId = MgCrc("P_RemasteredSettings");

    // REMASTER tab button: the ENHANCED one, to our page
    MgNode remTab = enhancedTab;
    MgRename(remTab, "B_Remastered");
    MgSet(remTab, "LABEL", "REMASTER");
    MgTabTarget(remTab, mainId);
    MgPlace(remTab, RS_TAB_X2[1], RS_ROW2_Y);
    const unsigned enhId = MgCrc("B_Enhanced"), remId = MgCrc("B_Remastered");
    int pages = 0;
    for (const char* name : RS_TAB_PAGES) {
        MgNode* page = RsFindPage(*pkg, name);
        if (!page) continue;
        if (stock) { pages += page != enhanced && MgChild(*page, "B_Remastered"); continue; }   // (there already)
        MgNode tab = remTab;
        if (MgNode* enh = MgChild(*page, "B_Enhanced")) {     // REMASTER goes where ENHANCED leads
            MgNeighbors(tab, MgNeighbor(*enh, "UP"), MgNeighbor(*enh, "DOWN"), enhId, 0);
            MgNeighbors(*enh, MgNeighbor(*enh, "UP"), MgNeighbor(*enh, "DOWN"), MgNeighbor(*enh, "LEFT"), remId);
        } else {
            MgNeighbors(tab, MgCrc("B_Display"), 0, 0, 0);
        }
        if (!RsSecondRow(*page, &tab, page == enhanced ? "ENHANCED" : 0)) { why = std::string("no tab line on ") + name; return false; }
        if (page == enhanced) RsCenterEnhanced(*page);
        pages++;
    }

    // our pages' frame: Enhanced's without its rows (and stock: the templates)
    if (MgNode* c = MgGet(frame, "CHILDREN")) {
        std::vector<MgNode> keep;
        for (MgNode& k : c->kids) {
            const std::string name = MgVal(k, "NAME");
            if (k.tag != "COUNT" && (k.tag == "CHECKBOXINST" || (k.tag == "TEXT" && name != "L_Title"))) continue;
            if (name == "B_FPSLimit" || name == "Lst_FPSLimit" || name == "Slider_FPSLimit" || name == "B_VoiceOptions")
                continue;                                 // (stock: the templates on it)
            keep.push_back(k);
        }
        c->kids = keep;
    }
    if (stock) {                                          // REMASTER the pressed fourth tab
        if (MgNode* pressed = MgChild(frame, "A_PressBouton")) MgSet(*pressed, "LABEL", "REMASTER");
    } else {
        MgNode enhOnOurs = enhancedTab;                   // ENHANCED as a button on our pages
        MgNeighbors(enhOnOurs, MgCrc("B_Display"), 0, 0, 0);
        MgAdd(frame, enhOnOurs);
        if (!RsSecondRow(frame, 0, "REMASTER")) { why = "no tab line on our page"; return false; }
    }
    // the REMASTER page: its rows, the categories under them; a category's page: its name, its
    // rows, BACK under them (Display's ADVANCED row: its button, line and side fills)
    MgNode* barLine = MgChild(*display, "stroke11");
    MgNode* barLeft = MgChild(*display, "stroke12");
    MgNode* barRight = MgChild(*display, "stroke13");
    if (!barLine || !barLeft || !barRight) { why = "no ADVANCED row"; return false; }
    std::vector<MgNode> ours(RS_PAGE_N, frame);
    for (int p = 0; p < RS_PAGE_N; p++) {
        MgNode& page = ours[p];
        MgRename(page, RsPageName(p));
        int panelTop, panelBottom;                        // its darker panel and lines around the content
        RsPanel(p - 1, panelTop, panelBottom);
        RsSetPanel(page, panelTop, panelBottom);
        std::vector<std::string> chain;
        if (p) {
            for (MgNode* n : {barLine, barLeft, barRight}) MgAdd(page, *n);
        }
        std::vector<MgNode> popups;
        for (int row = 0; row < RS_ROW_N; row++) {
            if (RS_ROWS[row].cat != p - 1) continue;
            RsAddRow(page, t, row, popups);
            if (!RsControl(row).empty()) chain.push_back(RsControl(row));
        }
        for (int c = 0; c < RS_CAT_N; c++) {                 // the categories under this page
            if (RS_CATS[c].parent != p - 1) continue;
            int x, y;
            RsCatPlace(c, x, y);
            MgAdd(page, RsItem(t, RsName("B_", RS_CATS[c].key), p ? RS_CATS[c].blabel : RS_CATS[c].label, x, y,
                               MgCrc(RsPageName(c + 1).c_str()), p != 0));
            chain.push_back(RsName("B_", RS_CATS[c].key));
        }
        {                                                  // the version / the category's name: in the
            const int y = (g_rsContentY + panelTop) / 2;   // middle of the room above the panel
            const char* text = !p ? "VERSION" : RS_CATS[p - 1].parent < 0 ? RS_CATS[p - 1].label : RS_CATS[p - 1].blabel;
            MgAdd(page, RsCentredText(t.sliderValue, p ? "L_RsPageName" : "L_RsVersion", 56, y - 10, 566, y + 10, text));
            // (settings_page.inc RsLocalize: in the text language, the version's number, a sub-category's
            // parent before it: SUBTITLES > FONT)
        }
        int picTop, picBottom;
        if (p && !strcmp(RS_CATS[p - 1].key, RS_PICTURE_CAT) && RsPictureRect(p - 1, picTop, picBottom)) {
            // the picture's view: < NORMAL > (the arrows: the sliders' own buttons)
            const int y = picBottom + 8;
            for (int side = 0; side < 2; side++) {
                MgNode n = t.listButton;
                MgRename(n, side ? "B_RsViewNext" : "B_RsViewPrev");
                MgSetLink(n, MgCrc(side ? "B_ListFooter" : "B_ListHeader"));
                MgPos(n, side ? RS_PIC_R - 16 : RS_PIC_L, side ? y - 2 : y);   // (the right arrow's image: 7 lower, turned)
                MgAdd(page, n);
                chain.push_back(side ? "B_RsViewNext" : "B_RsViewPrev");
            }
            MgAdd(page, RsCentredText(t.sliderValue, "L_RsViewName", RS_PIC_L + 20, y - 6, RS_PIC_R - 20, y + 14, "NORMAL"));
        }
        if (p) {                                           // BACK: to its parent's page, last
            MgNode back = *src[14];
            MgRename(back, "B_RsBack");
            MgSet(back, "LABEL", "BACK");
            MgTabTarget(back, MgCrc(RsPageName(RS_CATS[p - 1].parent + 1).c_str()));
            MgAdd(page, back);
            chain.push_back("B_RsBack");
        }
        MgAdd(page, t.catchAll);
        for (const MgNode& n : popups) MgAdd(page, n);    // (drawn over the rest)
        RsLinkChain(page, chain, MgCrc(stock ? "B_Sounds" : "B_Enhanced"));
        if (MgNode* a = MgChild(page, "B_RsViewPrev"))      // the view's arrows: left / right of each other
            if (MgNode* b = MgChild(page, "B_RsViewNext")) {
                if (MgNode* n = MgGet(*a, "NEIGHBORS")) MgSet(*n, "RIGHT", std::to_string(MgCrc("B_RsViewNext")));
                if (MgNode* n = MgGet(*b, "NEIGHBORS")) MgSet(*n, "LEFT", std::to_string(MgCrc("B_RsViewPrev")));
            }
        int prev = -1;                                     // two in a row: also left / right of each other
        for (int c = 0; c < RS_CAT_N; c++) {
            if (!p || RS_CATS[c].parent != p - 1) continue;
            if (prev >= 0) {
                const std::string a = RsName("B_", RS_CATS[prev].key), b = RsName("B_", RS_CATS[c].key);
                MgNode* na = MgChild(page, a.c_str());
                MgNode* nb = MgChild(page, b.c_str());
                if (MgNode* n = na ? MgGet(*na, "NEIGHBORS") : 0) MgSet(*n, "RIGHT", std::to_string(MgCrc(b.c_str())));
                if (MgNode* n = nb ? MgGet(*nb, "NEIGHBORS") : 0) MgSet(*n, "LEFT", std::to_string(MgCrc(a.c_str())));
                prev = -1;
            } else {
                prev = c;
            }
        }
    }

    // the grid cells' slider track: the sliders' one, narrow
    MgNode narrowTrack = RsWiden(*src[12], "A_RsTrackNarrow", RS_TRACK_W - 475);
    MgNode halfTrack = RsWiden(*src[12], "A_RsTrackHalf", RS_HTRACK_W - 475);

    // wide tabs everywhere
    MgNode wideTab = RsWiden(*src[15], "B_TabItemWide", RS_TAB_W - 131);
    MgNode widePress = RsWiden(*src[16], "A_TabPressWide", RS_TAB_W - 131);
    const unsigned tabId = MgCrc("B_TabItem"), pressId = MgCrc("A_TabPress");
    const unsigned wideTabId = MgCrc("B_TabItemWide"), widePressId = MgCrc("A_TabPressWide");
    if (!stock) {                                          // (stock: four tabs in the row, as they are)
        for (const char* name : RS_TAB_PAGES)
            if (MgNode* page = RsFindPage(*pkg, name)) RsWideTabs(*page, tabId, pressId, wideTabId, widePressId);
        for (MgNode& page : ours) RsWideTabs(page, tabId, pressId, wideTabId, widePressId);
    }
    for (MgNode& page : ours) MgRecount(page);

    // after Enhanced's page
    MgNode* children = MgGet(*pkg, "CHILDREN");
    size_t at = 0;
    for (size_t i = 0; i < children->kids.size(); i++)
        if (&children->kids[i] == enhanced) at = i + 1;
    children->kids.insert(children->kids.begin() + at, ours.begin(), ours.end());
    if (stock)                                             // Enhanced's page (the templates') gone
        for (size_t i = 0; i < children->kids.size(); i++)
            if (children->kids[i].tag == "Page" && MgVal(children->kids[i], "NAME") == "P_EnhancedSettings") {
                children->kids.erase(children->kids.begin() + i);
                break;
            }
    for (const MgNode* add : {&wideTab, &widePress, &wideItem, &halfItem, &narrowTrack, &halfTrack, &listButtonNarrow,
                              &listItemNarrow, &listEdgeNarrow, &keyCell}) {   // the new templates after the ones they copy
        const std::string of = add == &wideTab ? "B_TabItem" : add == &widePress ? "A_TabPress"
                               : add == &wideItem || add == &halfItem ? "B_MainItem7"
                               : add == &listButtonNarrow ? "B_common" : add == &listItemNarrow ? "B_common2"
                               : add == &listEdgeNarrow ? "A_DropDownHeaderFooter"
                               : add == &keyCell ? "B_controls_itemA" : "A_surface";   // (tracks)
        for (size_t i = 0; i < children->kids.size(); i++)
            if (children->kids[i].tag != "Page" && MgVal(children->kids[i], "NAME") == of) {
                children->kids.insert(children->kids.begin() + i + 1, *add);
                break;
            }
    }
    MgRecount(*pkg);
    out.clear();
    MgWrite(root, out);
    why = std::to_string(pages) + " tab pages, " + std::to_string(RS_CAT_N) + " categories";
    return true;
}
