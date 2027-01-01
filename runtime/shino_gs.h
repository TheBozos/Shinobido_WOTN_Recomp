// Shinobido's GS translator: the GS registers the game's GIF packets set, its vertices drawn natively and its image
// transfers kept for the textures (runtime/shino_gs_state.cpp). The GIF and VIF parsing is runtime/shino_gs.cpp.
#pragma once
#include "bozo/state.h"
#include <cstdint>

#include <memory>
#include <vector>

namespace bozo::render
{
    struct Vertex;
    struct Texture;
}

namespace shino::gs
{
    // A native draw (runtime/shino_native3d.cpp): triangles in the object's space with their object-to-GS-screen matrix
    // (column c is matrix[4c..4c+3]: GS pixels times w, GS Z times w, w), drawn with PRIM `prim`'s attributes (~0: the
    // PRIM set) and its context's registers and texture, in the frame's order with the GS packets' draws. `nearCut`: the caller cut them at the
    // camera's near plane; `behind`: those it cut or left out there, whole (keepsBehind). `numbers`: with keepsPoses, each
    // triangle's in its object (the same from one frame to the next; 0: none, a cut one). `character`: a character's, the
    // soft edges of its hair and clothes hide nothing behind them (issue #69).
    void nativeTriangles(uint64_t prim, const float matrix[16], const bozo::render::Vertex *vertices, uint32_t count, bool nearCut = false,
                         const bozo::render::Vertex *behind = nullptr, uint32_t behindCount = 0, const uint32_t *numbers = nullptr,
                         bool character = false);
    // The object's triangles that are not drawn (facing away, off the picture, cut), whole, with their numbers: where they are
    // now, for the frames towards the next one if it draws them.
    void hiddenTriangles(const bozo::render::Vertex *vertices, uint32_t count, const uint32_t *numbers);
    // Frames are drawn between the game's: the camera there is not the one the triangles are cut for, and may still see
    // what is behind the newer one.
    bool keepsBehind();
    // The same, of an object whose vertices move in its own space from frame to frame (a character's pose, its bones applied):
    // its triangles are drawn between the two frames' places (Renderer::drawTracked).
    bool keepsPoses();
    // The object the next native draws belong to (frames between the game's: Renderer::setKey): `kind` what it is
    // (its mesh: the same from one frame to the next), 0 none (drawn as the newer frame has it). Its key is the kind and
    // how many of that kind the frame drew before it.
    // toObject: the world to its space (column-major, 16), when the game gave it.
    void nativeObject(uint64_t kind, bool posed = false, const float *toObject = nullptr);
    // A native 2D draw: primitives of PRIM `prim` whose vertices are already the GS's (XY 12.4 as XYZ2 takes it, Z, F,
    // RGBA, S T Q), drawn as the GS translator draws its own (the same vertices, sprites, Q), the last vertex of each
    // with ADC set not drawn; the GS's registers left as the packets would leave them (PRIM, RGBAQ, ST, Q).
    struct ScreenVertex
    {
        uint32_t x = 0, y = 0, z = 0, fog = 0xFF, rgba = 0;
        float s = 0, t = 0, q = 1;
        bool adc = false;
    };
    // Widescreen (Hor+): the picture shown at 16:9, the main camera's view widened by the game itself (shino_port.cpp);
    // Place for the 2D: the particles (in the 3D's place: as their view is) or the HUD (each triangle 3/4 as wide
    // towards its third of the screen: the left edge, the centre or the right edge, its own shape kept).
    enum class Place
    {
        Scene,
        Hud,
    };
    // The particles (PRIM a sprite), when frames are drawn between the game's (drawsBetween): the same, each a square facing the
    // camera at a place in the world, with the camera's matrix (as nativeTriangles takes it), so that those frames turn with
    // the camera and it goes on moving in them. `corners`: each one's GS vertices, two. `first`: a list of them starts.
    struct WorldSprite
    {
        float at[3];              // its middle
        float across[3], down[3]; // from there to its sides
        float size[2];
    };
    bool drawsBetween();
    void worldSprites(uint64_t prim, const float matrix[16], const WorldSprite *sprites, const ScreenVertex *corners, uint32_t count, bool first);
    void screenPrimitives(uint64_t prim, const ScreenVertex *vertices, uint32_t count, Place place = Place::Scene);
    // The window's hooks (window builds): the widescreen shape wanted (the Video tab's setting: 16/9, 16/10, 21:9's
    // 64/27, 32/9, 48/9, or 0 off), the shape the HUD keeps within (the Video tab's HUD row; 0 the picture's), and the
    // picture's shape for the frame flipped (that shape, or 0 the default 4:3). SHINO_WIDESCREEN=1 (16:9), =16:10,
    // =21:9, =32:9 or =48:9 wants it without a window (tests); SHINO_WIDESCREEN_HUD=4:3, 16:10 ... the HUD within it.
    extern float (*widescreenWanted)();
    extern float (*widescreenHudWanted)();
    extern void (*widescreenShown)(float aspect);
    float widescreenAspect(); // the shape wanted now (the setting, SHINO_WIDESCREEN), 0 when off
    bool widescreenOn();      // wanted now
    // The HUD's span in a shape: the part of the screen's width its edges are at (1: the screen's edges; with the HUD
    // kept within a narrower shape, that area's: 1/2 for 16:9 in 32:9).
    float hudSpan(float aspect);
    // The part of a picture `aspect` wide that a HUD kept within the shape `hud` takes (1: at most all of it).
    float spanOf(float hud, float aspect);
    // The shape the main camera was widened to (shino_port.cpp, each time it sets the camera up): the HUD is narrowed
    // to match (a 4:3 picture's width in that shape).
    void widenedTo(float aspect); // (0: not wanted)
    // This frame built for the widened picture: the shape wanted and the frame before drew the main view's 3D (decided
    // at the flip; the camera is widened, the 2D narrowed and the picture shown wide by it, all of a frame alike).
    bool wideFrame();
    // The console's 4:3 view's width in this frame's (1 in a 4:3 one).
    float consoleShare();
    // Past the 4:3 view's sides the 3D is cut nearer than the console's near plane, at this times consoleShare(): the
    // picture's edge meets no nearer point there.
    constexpr float kSideNear = 0.8f;
    // The textures of a size the game's draws used since the last flip (decoded as they were drawn with; the game's
    // thread): the port's own pages find the game's font (1024 x 256) and brush (256 x 16) there (shino_menu.cpp),
    // wherever in GS memory the game put them.
    void drawnTextures(uint32_t width, uint32_t height, std::vector<std::shared_ptr<const bozo::render::Texture>> &out);
    // The view a scene pass sets up, as the port marks its GS set-up (DTHE's bits 8-15, shino_port.cpp): the main
    // camera's (widened for 16:9 by the game itself, or not) or another's (the radar's). A frame whose main view was
    // widened is shown 16:9. (The game draws all the views' objects before the last view's set-up: a mark does not
    // tell whose draws follow.)
    enum class ViewKind : uint8_t
    {
        Unmarked = 0,
        MainWide = 1,
        Main = 2,
        Other = 3,
    };
    // The game's screen clear (0x447d00's packet, marked by the port): its registers set as they come, its sprites (32
    // pixels wide columns) not drawn one by one but kept, then drawn as one rectangle when the clear's state ends (its
    // next register other than a sprite's, or the packet's end).
    void clearBegin();
    void clearEnd();
    // A packet that may be one the port did not mark (a save state's first frame): a clear when its registers come in
    // 0x447d00's order (FRAME, ZBUF, DTHE, TEST with depth always, XYOFFSET, SCISSOR, PRIM a sprite) before a vertex.
    void clearMaybe();
    // The GIF path the packets being read came by (SHINO_TRACE_PACKET_DRAWS: what is still drawn from packets).
    enum class Path : uint8_t
    {
        Vu1 = 1,    // PATH1, a VU1 XGKICK the native paths did not take
        Direct = 2, // PATH2, VIF1 DIRECT
        Gif = 3,    // PATH3, the GIF channel
    };
    void setPath(Path path);
    // A GS register written with its raw value (PRIM 0x00 ... LABEL 0x62): A+D, REGLIST, a tag's PRE.
    void writeRegister(uint32_t address, uint64_t value);
    // A PACKED quadword for register descriptor `r` (0x0 PRIM ... 0xe A+D, 0xf NOP).
    void packed(uint32_t r, uint64_t lo, uint64_t hi);
    // A PACKED tag's data in VU1 data memory (XGKICK): loops x nreg quadwords from quadword `at`, wrapping at 1024.
    void packedRun(const uint8_t *vuMemory, uint32_t at, uint64_t regs, uint32_t nreg, uint32_t loops);
    // A REGLIST value for descriptor `r` (the register address, 0x0-0xd).
    void reglist(uint32_t r, uint64_t value);
    // An IMAGE transfer's start (the BITBLTBUF / TRXPOS / TRXREG set before it) and its quadwords.
    void imageBegin();
    void imageData(const uint8_t *quadword);
    void reportState();
    // Save states (the port's section, shino_audio.cpp's installState): the GS local memory. The game sends most
    // textures again each frame, but some only once (the Mission Editor's menus): without it a loaded state drew
    // them blank. After a load every page counts as written, so the textures decoded from it are decoded again.
    void serializeMemory(bozo::state::Archive &a);
    // The flips so far (for traces keyed by frame).
    uint64_t flips();
}
