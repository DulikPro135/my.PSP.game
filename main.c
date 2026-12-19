#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspdebug.h>
#include <pspgu.h>
#include <pspgum.h>
#include <pspctrl.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

PSP_MODULE_INFO("MagicDuelPSP", 0, 2, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);

#define BUF_WIDTH  (512)
#define SCR_WIDTH  (480)
#define SCR_HEIGHT (272)
#define PI         (3.14159265f)

#define MAX_PROJ   24
#define MAX_PART   96
#define MAX_BEAMS  8
#define NUM_SPELLS 11
#define NUM_BOSSES 4
#define NUM_ARENAS 4

/* ABGR colors (0xAABBGGRR) for PSP GU_PSM_8888 */
#define COL_RED     0xFF3333FF
#define COL_RED_GL  0xAA2244FF
#define COL_YELLOW  0xFF22DDFF
#define COL_PURPLE  0xFFFF44CC
#define COL_BLUE    0xFFFF9922
#define COL_GREEN   0xFF44EE55
#define COL_WHITE   0xFFFFFFFF
#define COL_GRAY    0xFF666666
#define COL_DARK    0xFF141110
#define COL_CYAN    0xFFFFFF44
#define COL_ORANGE  0xFF2277FF
#define COL_WOOD    0xFF2A3B52
#define COL_WOOD_DK 0xFF1A2535
#define COL_ROBE    0xFF222226
#define COL_CLOAK   0xFF1A1E2A
#define COL_SKIN    0xFF9EB4CC

static unsigned int __attribute__((aligned(16))) gu_list[262144];
static unsigned int __attribute__((aligned(16))) tex_stone[128 * 128];
static unsigned int __attribute__((aligned(16))) tex_wood[64 * 64];
static unsigned int __attribute__((aligned(16))) tex_glow[32 * 32];

static int running = 1;
static float global_time = 0.0f;

typedef struct {
    unsigned int color;
    float x, y, z;
} VtxC;

typedef struct {
    float u, v;
    unsigned int color;
    float x, y, z;
} VtxTC;

typedef struct {
    unsigned int color;
    float x, y, z;
} Vtx2D;

typedef enum {
    CAT_RED = 0,
    CAT_YELLOW = 1,
    CAT_PURPLE = 2
} SpellCat;

typedef struct {
    const char *name;
    SpellCat cat;
    float damage;
    float cooldown;
    float speed;
    unsigned int color;
} SpellDef;

static const SpellDef SPELLS[NUM_SPELLS] = {
    { "Levioso",    CAT_YELLOW, 12.0f, 1.8f, 20.0f, COL_YELLOW },
    { "Accio",      CAT_PURPLE, 10.0f, 2.0f, 24.0f, COL_PURPLE },
    { "Incendio",   CAT_RED,    24.0f, 2.2f, 12.0f, COL_ORANGE },
    { "Confringo",  CAT_RED,    28.0f, 2.5f, 22.0f, COL_RED    },
    { "Expelliarm", CAT_RED,    18.0f, 2.4f, 26.0f, COL_RED    },
    { "Depulso",    CAT_PURPLE, 16.0f, 2.0f, 22.0f, COL_PURPLE },
    { "Glacius",    CAT_YELLOW, 14.0f, 2.8f, 22.0f, COL_CYAN   },
    { "Diffindo",   CAT_RED,    22.0f, 2.2f, 28.0f, COL_RED    },
    { "Bombarda",   CAT_RED,    38.0f, 4.0f, 18.0f, COL_ORANGE },
    { "Arresto",    CAT_YELLOW, 10.0f, 3.0f, 22.0f, COL_YELLOW },
    { "Descendo",   CAT_PURPLE, 22.0f, 2.6f, 20.0f, COL_PURPLE }
};

static const char *BOSS_NAMES[NUM_BOSSES] = {
    "Ashwinder Duelist",
    "Armored Mountain Troll",
    "Pensieve Guardian",
    "Acromantula Matriarch"
};

static const char *ARENA_NAMES[NUM_ARENAS] = {
    "Great Hall Stage",
    "Forbidden Forest",
    "Clock Tower Courtyard",
    "Ancient Magic Vault"
};

static const unsigned int ARENA_FOG[NUM_ARENAS] = {
    0xFF141822, /* Warm dark dusk */
    0xFF121C14, /* Misty forest night */
    0xFF1E1C20, /* Moody courtyard */
    0xFF1A1216  /* Ancient vault */
};

static const unsigned int ARENA_TINT[NUM_ARENAS] = {
    0xFF8C9AA8,
    0xFF6B8A72,
    0xFF999CA4,
    0xFF8A7A9A
};

typedef struct {
    int active;
    float x1, y1, z1;
    float x2, y2, z2;
    float life, max_life;
    unsigned int color;
    float seed;
} Beam;

typedef struct {
    int active;
    int from_player;
    int spell_idx;
    float x, y, z;
    float vx, vy, vz;
    float life;
    float radius;
    unsigned int color;
} Projectile;

typedef struct {
    int active;
    float x, y, z;
    float vx, vy, vz;
    float life, max_life;
    float size;
    unsigned int color;
} Particle;

typedef struct {
    float x, y, z;
    float vy;
    float yaw;
    float hp, max_hp;
    float roll_timer, roll_cd;
    float protego_timer;
    float tri_hold_timer;
    float immortal_timer;
    float boss_immune_timer;
    float slow_timer;
    float spell_lock_timer;
    float basic_cd;
    float cast_anim;
    float hit_flash;
    float wand_flare;
    unsigned int flare_col;
    int on_ground;
    int on_broom;
    int potions_heal;
    int potions_imm;
    int potions_boss;
    int lock_on;
    int equipped[4];
    float spell_cd[4];
} Player;

typedef struct {
    int type;
    float x, y, z;
    float yaw;
    float hp, max_hp;
    int shield;
    float shield_timer;
    float atk_timer;
    float telegraph_timer;
    int telegraph_kind;
    float special_timer;
    float stun_timer;
    float lift_timer;
    float freeze_timer;
    float slow_timer;
    float hit_flash;
    float phase_angle;
} Boss;

static Player P;
static Boss B;
static Projectile projs[MAX_PROJ];
static Particle parts[MAX_PART];
static Beam beams[MAX_BEAMS];

static float cam_yaw = 0.0f;
static float cam_pitch = 0.14f;
static int current_arena = 0;
static int current_boss = 0;
static int game_state = 0;
static int show_item_wheel = 0;
static int show_spell_menu = 0;
static int item_sel = 0;
static int swap_slot = 0;
static int swap_cursor = 0;
static unsigned int prev_btns = 0;
static int hitstop_frames = 0;
static float match_timer = 0.0f;
static int combo_count = 0;

int exit_callback(int arg1, int arg2, void *common) {
    running = 0;
    return 0;
}

int callback_thread(SceSize args, void *argp) {
    int cbid = sceKernelCreateCallback("Exit Callback", exit_callback, NULL);
    sceKernelRegisterExitCallback(cbid);
    sceKernelSleepThreadCB();
    return 0;
}

void setup_callbacks(void) {
    int thid = sceKernelCreateThread("update_thread", callback_thread, 0x11, 0xFA0, 0, 0);
    if (thid >= 0) sceKernelStartThread(thid, 0, 0);
}

/* Simple hash for procedural noise */
static int hash2(int x, int y) {
    int n = x * 374761393 + y * 668265263;
    n = (n ^ (n >> 13)) * 1274126177;
    return (n ^ (n >> 16)) & 0xFF;
}

static void generate_textures(void) {
    int x, y;
    /* Damp cobblestone texture (128x128) */
    for (y = 0; y < 128; y++) {
        for (x = 0; x < 128; x++) {
            int row = y / 16;
            int ox = (row & 1) ? 16 : 0;
            int bx = (x + ox) % 32;
            int by = y % 16;
            int mortar = (bx < 2 || by < 2);
            int n = hash2(x >> 1, y >> 1) - 128;
            int base = mortar ? 34 : (62 + (n >> 3));
            /* Mossy green hint in crevices + subtle warm tint */
            int r = base + (mortar ? 2 : 6);
            int g = base + (mortar ? 10 : 8);
            int b = base - (mortar ? 4 : 2);
            if (r < 0) r = 0; if (r > 255) r = 255;
            if (g < 0) g = 0; if (g > 255) g = 255;
            if (b < 0) b = 0; if (b > 255) b = 255;
            tex_stone[y * 128 + x] = 0xFF000000 | (b << 16) | (g << 8) | r;
        }
    }

    /* Dark weathered wood planks texture (64x64) */
    for (y = 0; y < 64; y++) {
        for (x = 0; x < 64; x++) {
            int plank = (y % 16 == 0);
            int grain = hash2(x >> 2, y) >> 4;
            int r = plank ? 24 : (58 + grain);
            int g = plank ? 18 : (40 + (grain >> 1));
            int b = plank ? 12 : (28 + (grain >> 2));
            tex_wood[y * 64 + x] = 0xFF000000 | (b << 16) | (g << 8) | r;
        }
    }

    /* Soft radial glow sprite (32x32) for spells, sparks, torches */
    for (y = 0; y < 32; y++) {
        for (x = 0; x < 32; x++) {
            float dx = (x - 15.5f) / 15.5f;
            float dy = (y - 15.5f) / 15.5f;
            float d = sqrtf(dx * dx + dy * dy);
            float a = 1.0f - d;
            if (a < 0.0f) a = 0.0f;
            a = a * a;
            unsigned int alpha = (unsigned int)(a * 255.0f);
            tex_glow[y * 32 + x] = (alpha << 24) | 0x00FFFFFF;
        }
    }
    sceKernelDcacheWritebackAll();
}

static void spawn_particles(float x, float y, float z, unsigned int color, int count, float speed, float size) {
    int i, spawned = 0;
    for (i = 0; i < MAX_PART && spawned < count; i++) {
        if (!parts[i].active) {
            parts[i].active = 1;
            parts[i].x = x; parts[i].y = y; parts[i].z = z;
            parts[i].vx = ((rand() % 100) / 50.0f - 1.0f) * speed;
            parts[i].vy = ((rand() % 100) / 100.0f) * speed * 0.8f + 0.5f;
            parts[i].vz = ((rand() % 100) / 50.0f - 1.0f) * speed;
            parts[i].max_life = 0.35f + ((rand() % 100) / 220.0f);
            parts[i].life = parts[i].max_life;
            parts[i].size = size;
            parts[i].color = color;
            spawned++;
        }
    }
}

static void spawn_beam(float x1, float y1, float z1, float x2, float y2, float z2, unsigned int col) {
    int i;
    for (i = 0; i < MAX_BEAMS; i++) {
        if (!beams[i].active) {
            beams[i].active = 1;
            beams[i].x1 = x1; beams[i].y1 = y1; beams[i].z1 = z1;
            beams[i].x2 = x2; beams[i].y2 = y2; beams[i].z2 = z2;
            beams[i].max_life = 0.24f;
            beams[i].life = beams[i].max_life;
            beams[i].color = col;
            beams[i].seed = (float)(rand() % 1000) * 0.01f;
            break;
        }
    }
}

static void spawn_proj(int from_player, int spell_idx, float x, float y, float z, float dx, float dy, float dz, float spd, float rad, unsigned int col) {
    int i;
    float len = sqrtf(dx * dx + dy * dy + dz * dz);
    if (len < 0.001f) len = 1.0f;
    for (i = 0; i < MAX_PROJ; i++) {
        if (!projs[i].active) {
            projs[i].active = 1;
            projs[i].from_player = from_player;
            projs[i].spell_idx = spell_idx;
            projs[i].x = x; projs[i].y = y; projs[i].z = z;
            projs[i].vx = (dx / len) * spd;
            projs[i].vy = (dy / len) * spd;
            projs[i].vz = (dz / len) * spd;
            projs[i].life = 2.5f;
            projs[i].radius = rad;
            projs[i].color = col;
            break;
        }
    }
}

static void get_wand_tip(float *wx, float *wy, float *wz) {
    float s = sinf(P.yaw), c = cosf(P.yaw);
    /* Right shoulder offset + forward wand reach */
    *wx = P.x + c * 0.55f + s * 1.15f;
    *wy = P.y + 1.38f;
    *wz = P.z - s * 0.55f + c * 1.15f;
}

static void reset_battle(int boss_idx, int arena_idx) {
    int i;
    current_boss = boss_idx % NUM_BOSSES;
    current_arena = arena_idx % NUM_ARENAS;

    memset(&P, 0, sizeof(P));
    P.x = 0.0f; P.y = 0.0f; P.z = 7.5f;
    P.yaw = PI;
    P.hp = P.max_hp = 100.0f;
    P.on_ground = 1;
    P.potions_heal = 5;
    P.potions_imm = 2;
    P.potions_boss = 2;
    P.lock_on = 1;
    P.equipped[0] = 0; /* Tri: Levioso */
    P.equipped[1] = 1; /* Sq:  Accio */
    P.equipped[2] = 2; /* O:   Incendio */
    P.equipped[3] = 3; /* X:   Confringo */

    memset(&B, 0, sizeof(B));
    B.type = current_boss;
    B.x = 0.0f; B.y = 0.0f; B.z = -3.5f;
    B.hp = B.max_hp = 260.0f + current_boss * 80.0f;
    B.shield = current_boss % 3;
    B.shield_timer = 11.0f;
    B.atk_timer = 1.9f;
    B.special_timer = 10.0f;

    for (i = 0; i < MAX_PROJ; i++) projs[i].active = 0;
    for (i = 0; i < MAX_PART; i++) parts[i].active = 0;
    for (i = 0; i < MAX_BEAMS; i++) beams[i].active = 0;

    cam_yaw = 0.0f;
    cam_pitch = 0.14f;
    match_timer = 0.0f;
    combo_count = 0;
    show_item_wheel = 0;
    show_spell_menu = 0;
    game_state = 1;
}

static unsigned int shade_color(unsigned int col, float mult) {
    int r = (int)((col & 0xFF) * mult);
    int g = (int)(((col >> 8) & 0xFF) * mult);
    int b = (int)(((col >> 16) & 0xFF) * mult);
    if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
    return (col & 0xFF000000) | (b << 16) | (g << 8) | r;
}

static void draw_box(float w, float h, float d, unsigned int col) {
    float hw = w * 0.5f, hh = h * 0.5f, hd = d * 0.5f;
    unsigned int c_top = shade_color(col, 1.25f);
    unsigned int c_fnt = shade_color(col, 0.95f);
    unsigned int c_bck = shade_color(col, 0.72f);
    unsigned int c_sid = shade_color(col, 0.62f);
    unsigned int c_bot = shade_color(col, 0.45f);
    VtxC *v = (VtxC *)sceGuGetMemory(36 * sizeof(VtxC));
    VtxC data[36] = {
        {c_fnt,-hw,-hh, hd},{c_fnt, hw,-hh, hd},{c_fnt, hw, hh, hd},
        {c_fnt,-hw,-hh, hd},{c_fnt, hw, hh, hd},{c_fnt,-hw, hh, hd},
        {c_bck, hw,-hh,-hd},{c_bck,-hw,-hh,-hd},{c_bck,-hw, hh,-hd},
        {c_bck, hw,-hh,-hd},{c_bck,-hw, hh,-hd},{c_bck, hw, hh,-hd},
        {c_top,-hw, hh, hd},{c_top, hw, hh, hd},{c_top, hw, hh,-hd},
        {c_top,-hw, hh, hd},{c_top, hw, hh,-hd},{c_top,-hw, hh,-hd},
        {c_bot,-hw,-hh,-hd},{c_bot, hw,-hh,-hd},{c_bot, hw,-hh, hd},
        {c_bot,-hw,-hh,-hd},{c_bot, hw,-hh, hd},{c_bot,-hw,-hh, hd},
        {c_sid, hw,-hh, hd},{c_sid, hw,-hh,-hd},{c_sid, hw, hh,-hd},
        {c_sid, hw,-hh, hd},{c_sid, hw, hh,-hd},{c_sid, hw, hh, hd},
        {c_sid,-hw,-hh,-hd},{c_sid,-hw,-hh, hd},{c_sid,-hw, hh, hd},
        {c_sid,-hw,-hh,-hd},{c_sid,-hw, hh, hd},{c_sid,-hw, hh,-hd},
    };
    memcpy(v, data, sizeof(data));
    sceGumDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, 36, NULL, v);
}

static void draw_tex_box(float w, float h, float d, unsigned int col, float u_rep, float v_rep) {
    float hw = w * 0.5f, hh = h * 0.5f, hd = d * 0.5f;
    unsigned int c_top = shade_color(col, 1.15f);
    unsigned int c_sid = shade_color(col, 0.78f);
    VtxTC *v = (VtxTC *)sceGuGetMemory(36 * sizeof(VtxTC));
    VtxTC data[36] = {
        {0,v_rep,c_sid,-hw,-hh, hd},{u_rep,v_rep,c_sid, hw,-hh, hd},{u_rep,0,c_sid, hw, hh, hd},
        {0,v_rep,c_sid,-hw,-hh, hd},{u_rep,0,c_sid, hw, hh, hd},{0,0,c_sid,-hw, hh, hd},
        {0,v_rep,c_sid, hw,-hh,-hd},{u_rep,v_rep,c_sid,-hw,-hh,-hd},{u_rep,0,c_sid,-hw, hh,-hd},
        {0,v_rep,c_sid, hw,-hh,-hd},{u_rep,0,c_sid,-hw, hh,-hd},{0,0,c_sid, hw, hh,-hd},
        {0,v_rep,c_top,-hw, hh, hd},{u_rep,v_rep,c_top, hw, hh, hd},{u_rep,0,c_top, hw, hh,-hd},
        {0,v_rep,c_top,-hw, hh, hd},{u_rep,0,c_top, hw, hh,-hd},{0,0,c_top,-hw, hh,-hd},
        {0,0,c_sid,-hw,-hh,-hd},{u_rep,0,c_sid, hw,-hh,-hd},{u_rep,v_rep,c_sid, hw,-hh, hd},
        {0,0,c_sid,-hw,-hh,-hd},{u_rep,v_rep,c_sid, hw,-hh, hd},{0,v_rep,c_sid,-hw,-hh, hd},
        {0,v_rep,c_sid, hw,-hh, hd},{u_rep,v_rep,c_sid, hw,-hh,-hd},{u_rep,0,c_sid, hw, hh,-hd},
        {0,v_rep,c_sid, hw,-hh, hd},{u_rep,0,c_sid, hw, hh,-hd},{0,0,c_sid, hw, hh, hd},
        {0,v_rep,c_sid,-hw,-hh,-hd},{u_rep,v_rep,c_sid,-hw,-hh, hd},{u_rep,0,c_sid,-hw, hh, hd},
        {0,v_rep,c_sid,-hw,-hh,-hd},{u_rep,0,c_sid,-hw, hh, hd},{0,0,c_sid,-hw, hh,-hd},
    };
    memcpy(v, data, sizeof(data));
    sceGumDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, 36, NULL, v);
}

static void draw_glow_sprite(float x, float y, float z, float size, unsigned int col, float cam_yaw_rad) {
    float hs = size * 0.5f;
    float cx = cosf(cam_yaw_rad) * hs;
    float cz = -sinf(cam_yaw_rad) * hs;
    VtxTC *v = (VtxTC *)sceGuGetMemory(6 * sizeof(VtxTC));
    v[0].u = 0; v[0].v = 1; v[0].color = col; v[0].x = x - cx; v[0].y = y - hs; v[0].z = z - cz;
    v[1].u = 1; v[1].v = 1; v[1].color = col; v[1].x = x + cx; v[1].y = y - hs; v[1].z = z + cz;
    v[2].u = 1; v[2].v = 0; v[2].color = col; v[2].x = x + cx; v[2].y = y + hs; v[2].z = z + cz;
    v[3].u = 0; v[3].v = 1; v[3].color = col; v[3].x = x - cx; v[3].y = y - hs; v[3].z = z - cz;
    v[4].u = 1; v[4].v = 0; v[4].color = col; v[4].x = x + cx; v[4].y = y + hs; v[4].z = z + cz;
    v[5].u = 0; v[5].v = 0; v[5].color = col; v[5].x = x - cx; v[5].y = y + hs; v[5].z = z - cz;
    sceGumDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, 6, NULL, v);
}

static void draw_rect2d(float x, float y, float w, float h, unsigned int col) {
    Vtx2D *v = (Vtx2D *)sceGuGetMemory(6 * sizeof(Vtx2D));
    v[0].color = col; v[0].x = x;     v[0].y = y;     v[0].z = 0;
    v[1].color = col; v[1].x = x + w; v[1].y = y;     v[1].z = 0;
    v[2].color = col; v[2].x = x + w; v[2].y = y + h; v[2].z = 0;
    v[3].color = col; v[3].x = x;     v[3].y = y;     v[3].z = 0;
    v[4].color = col; v[4].x = x + w; v[4].y = y + h; v[4].z = 0;
    v[5].color = col; v[5].x = x;     v[5].y = y + h; v[5].z = 0;
    sceGuDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 6, NULL, v);
}

static void draw_diamond2d(float cx, float cy, float r, unsigned int col) {
    Vtx2D *v = (Vtx2D *)sceGuGetMemory(6 * sizeof(Vtx2D));
    v[0].color = col; v[0].x = cx;     v[0].y = cy - r; v[0].z = 0;
    v[1].color = col; v[1].x = cx + r; v[1].y = cy;     v[1].z = 0;
    v[2].color = col; v[2].x = cx;     v[2].y = cy + r; v[2].z = 0;
    v[3].color = col; v[3].x = cx;     v[3].y = cy - r; v[3].z = 0;
    v[4].color = col; v[4].x = cx;     v[4].y = cy + r; v[4].z = 0;
    v[5].color = col; v[5].x = cx - r; v[5].y = cy;     v[5].z = 0;
    sceGuDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 6, NULL, v);
}

static void draw_jagged_beam(const Beam *bm, float alpha) {
    const int segs = 12;
    float px[13], py[13], pz[13];
    int i;
    for (i = 0; i <= segs; i++) {
        float t = (float)i / (float)segs;
        float jitter = (i == 0 || i == segs) ? 0.0f : sinf(t * 25.0f + bm->seed + global_time * 40.0f) * 0.38f;
        float jety   = (i == 0 || i == segs) ? 0.0f : cosf(t * 31.0f + bm->seed * 2.0f) * 0.25f;
        px[i] = bm->x1 + (bm->x2 - bm->x1) * t + jitter;
        py[i] = bm->y1 + (bm->y2 - bm->y1) * t + jety;
        pz[i] = bm->z1 + (bm->z2 - bm->z1) * t;
    }

    unsigned int outer_a = (unsigned int)(alpha * 190.0f) << 24;
    unsigned int core_a  = (unsigned int)(alpha * 255.0f) << 24;
    unsigned int c_outer = outer_a | (bm->color & 0x00FFFFFF);
    unsigned int c_core  = core_a  | 0x00FFFFFF;

    /* Draw outer colored ribbon */
    VtxC *v = (VtxC *)sceGuGetMemory(segs * 6 * sizeof(VtxC));
    for (i = 0; i < segs; i++) {
        float w = 0.14f;
        v[i*6+0] = (VtxC){c_outer, px[i],   py[i]-w,   pz[i]};
        v[i*6+1] = (VtxC){c_outer, px[i+1], py[i+1]-w, pz[i+1]};
        v[i*6+2] = (VtxC){c_outer, px[i+1], py[i+1]+w, pz[i+1]};
        v[i*6+3] = (VtxC){c_outer, px[i],   py[i]-w,   pz[i]};
        v[i*6+4] = (VtxC){c_outer, px[i+1], py[i+1]+w, pz[i+1]};
        v[i*6+5] = (VtxC){c_outer, px[i],   py[i]+w,   pz[i]};
    }
    sceGumLoadIdentity();
    sceGumDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, segs * 6, NULL, v);

    /* Bright white lightning core */
    VtxC *vc = (VtxC *)sceGuGetMemory(segs * 6 * sizeof(VtxC));
    for (i = 0; i < segs; i++) {
        float w = 0.045f;
        vc[i*6+0] = (VtxC){c_core, px[i],   py[i]-w,   pz[i]};
        vc[i*6+1] = (VtxC){c_core, px[i+1], py[i+1]-w, pz[i+1]};
        vc[i*6+2] = (VtxC){c_core, px[i+1], py[i+1]+w, pz[i+1]};
        vc[i*6+3] = (VtxC){c_core, px[i],   py[i]-w,   pz[i]};
        vc[i*6+4] = (VtxC){c_core, px[i+1], py[i+1]+w, pz[i+1]};
        vc[i*6+5] = (VtxC){c_core, px[i],   py[i]+w,   pz[i]};
    }
    sceGumDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, segs * 6, NULL, vc);
}

static void draw_wizard_player(void) {
    float wx, wy, wz;
    float bob = sinf(global_time * 5.0f) * 0.04f;
    unsigned int cloak_col = P.hit_flash > 0 ? COL_RED : (P.immortal_timer > 0 ? COL_CYAN : COL_CLOAK);
    unsigned int robe_col  = P.protego_timer > 0 ? COL_YELLOW : COL_ROBE;

    /* Base transform */
    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();
    ScePspFVector3 root = { P.x, P.y + bob, P.z };
    sceGumTranslate(&root);
    sceGumRotateY(P.yaw);

    /* Flying broom if mounted */
    if (P.on_broom) {
        sceGumPushMatrix();
        ScePspFVector3 bp = { 0.0f, 0.25f, 0.0f };
        sceGumTranslate(&bp);
        draw_box(0.18f, 0.14f, 2.8f, COL_WOOD);
        ScePspFVector3 br = { 0.0f, 0.0f, -1.5f };
        sceGumTranslate(&br);
        draw_box(0.36f, 0.30f, 0.7f, 0xFF336688);
        sceGumPopMatrix();
    }

    /* Long coat / robe skirt */
    sceGumPushMatrix();
    ScePspFVector3 sk = { 0.0f, 0.55f, 0.0f };
    sceGumTranslate(&sk);
    draw_box(0.68f, 1.05f, 0.52f, cloak_col);
    sceGumPopMatrix();

    /* Torso */
    sceGumPushMatrix();
    ScePspFVector3 tr = { 0.0f, 1.22f, 0.0f };
    sceGumTranslate(&tr);
    draw_box(0.74f, 0.62f, 0.44f, robe_col);
    sceGumPopMatrix();

    /* Layered shoulder cloak / scarf */
    sceGumPushMatrix();
    ScePspFVector3 sh = { 0.0f, 1.50f, -0.04f };
    sceGumTranslate(&sh);
    draw_box(0.88f, 0.18f, 0.56f, 0xFF2C2622);
    sceGumPopMatrix();

    /* Left arm raised for balance */
    sceGumPushMatrix();
    ScePspFVector3 la = { -0.52f, 1.38f, 0.08f };
    sceGumTranslate(&la);
    sceGumRotateZ(0.55f);
    draw_box(0.18f, 0.52f, 0.18f, cloak_col);
    sceGumPopMatrix();

    /* Right arm extended forward casting wand */
    sceGumPushMatrix();
    ScePspFVector3 ra = { 0.42f, 1.38f, 0.42f };
    sceGumTranslate(&ra);
    sceGumRotateX(PI * 0.5f - P.cast_anim * 0.25f);
    draw_box(0.18f, 0.68f, 0.18f, cloak_col);
    /* Wand */
    ScePspFVector3 wp = { 0.0f, 0.52f, 0.0f };
    sceGumTranslate(&wp);
    draw_box(0.06f, 0.55f, 0.06f, 0xFF203048);
    sceGumPopMatrix();

    /* Head + Flat-brimmed wizard hat */
    sceGumPushMatrix();
    ScePspFVector3 hd = { 0.0f, 1.72f, 0.0f };
    sceGumTranslate(&hd);
    draw_box(0.36f, 0.36f, 0.36f, COL_SKIN);
    ScePspFVector3 brim = { 0.0f, 0.20f, 0.0f };
    sceGumTranslate(&brim);
    draw_box(0.56f, 0.08f, 0.56f, 0xFF1A1818);
    ScePspFVector3 top = { 0.0f, 0.14f, 0.0f };
    sceGumTranslate(&top);
    draw_box(0.38f, 0.22f, 0.38f, 0xFF221E1E);
    sceGumPopMatrix();

    (void)wx; (void)wy; (void)wz;
}

static void draw_boss_model(void) {
    float scale = (B.type == 1) ? 1.45f : (B.type == 2 ? 1.3f : 1.0f);
    float sway = sinf(global_time * 3.0f) * 0.06f;
    unsigned int body = B.hit_flash > 0 ? COL_WHITE :
                        (B.freeze_timer > 0 ? COL_CYAN :
                        (B.stun_timer > 0 ? COL_YELLOW :
                        (B.type == 1 ? 0xFF424E3E :
                        (B.type == 2 ? 0xFF5A5C64 :
                        (B.type == 3 ? 0xFF2B222D : 0xFF3A3430)))));

    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();
    ScePspFVector3 root = { B.x, B.y + sway, B.z };
    sceGumTranslate(&root);
    sceGumRotateY(B.yaw);
    ScePspFVector3 sc = { scale, scale, scale };
    sceGumScale(&sc);

    /* Legs */
    sceGumPushMatrix();
    ScePspFVector3 ll = { -0.22f, 0.45f, 0.0f };
    sceGumTranslate(&ll);
    draw_box(0.24f, 0.90f, 0.26f, 0xFF1E1E22);
    sceGumPopMatrix();

    sceGumPushMatrix();
    ScePspFVector3 rl = { 0.22f, 0.45f, 0.0f };
    sceGumTranslate(&rl);
    draw_box(0.24f, 0.90f, 0.26f, 0xFF1E1E22);
    sceGumPopMatrix();

    /* Torso */
    sceGumPushMatrix();
    ScePspFVector3 tr = { 0.0f, 1.25f, 0.0f };
    sceGumTranslate(&tr);
    draw_box(0.76f, 0.78f, 0.44f, body);
    sceGumPopMatrix();

    /* Arms (staggered outward if hit!) */
    float arm_spread = (B.hit_flash > 0 || B.stun_timer > 0) ? 0.9f : 0.35f;
    sceGumPushMatrix();
    ScePspFVector3 la = { -0.52f, 1.38f, 0.0f };
    sceGumTranslate(&la);
    sceGumRotateZ(arm_spread);
    draw_box(0.20f, 0.65f, 0.20f, body);
    sceGumPopMatrix();

    sceGumPushMatrix();
    ScePspFVector3 ra = { 0.52f, 1.38f, 0.0f };
    sceGumTranslate(&ra);
    sceGumRotateZ(-arm_spread);
    draw_box(0.20f, 0.65f, 0.20f, body);
    sceGumPopMatrix();

    /* Head */
    sceGumPushMatrix();
    ScePspFVector3 hd = { 0.0f, 1.85f, 0.0f };
    sceGumTranslate(&hd);
    draw_box(0.38f, 0.38f, 0.38f, COL_SKIN);
    sceGumPopMatrix();

    /* Color-coded shield ring above head */
    if (B.shield >= 0) {
        unsigned int scol = (B.shield == 0) ? COL_RED : (B.shield == 1 ? COL_YELLOW : COL_PURPLE);
        sceGumPushMatrix();
        ScePspFVector3 sp = { 0.0f, 2.38f, 0.0f };
        sceGumTranslate(&sp);
        sceGumRotateY(global_time * 2.5f);
        draw_box(1.1f, 0.14f, 1.1f, scol);
        sceGumPopMatrix();
    }
}

static void cast_spell(int slot) {
    int s = P.equipped[slot];
    const SpellDef *sd = &SPELLS[s];
    float wx, wy, wz;
    if (P.spell_lock_timer > 0.0f || P.spell_cd[slot] > 0.0f) return;

    P.spell_cd[slot] = sd->cooldown;
    P.cast_anim = 1.0f;
    P.wand_flare = 0.30f;
    P.flare_col = sd->color;
    get_wand_tip(&wx, &wy, &wz);

    spawn_beam(wx, wy, wz, B.x, B.y + 1.4f, B.z, sd->color);
    spawn_proj(1, s, wx, wy, wz, B.x - wx, (B.y + 1.4f) - wy, B.z - wz, sd->speed, 0.55f, sd->color);
    spawn_particles(wx, wy, wz, sd->color, 8, 4.0f, 0.35f);
}

static void update_game(SceCtrlData *pad, float dt) {
    unsigned int pressed = pad->Buttons & ~prev_btns;
    float ax = ((float)pad->Lx - 128.0f) / 128.0f;
    float ay = ((float)pad->Ly - 128.0f) / 128.0f;
    int i;
    float dx, dz, dist;

    global_time += dt;
    if (fabsf(ax) < 0.18f) ax = 0.0f;
    if (fabsf(ay) < 0.18f) ay = 0.0f;

    if (game_state == 0) {
        if (pressed & PSP_CTRL_START || pressed & PSP_CTRL_CROSS) reset_battle(current_boss, current_arena);
        if (pressed & PSP_CTRL_RIGHT) current_boss = (current_boss + 1) % NUM_BOSSES;
        if (pressed & PSP_CTRL_LEFT)  current_boss = (current_boss + NUM_BOSSES - 1) % NUM_BOSSES;
        if (pressed & PSP_CTRL_UP)    current_arena = (current_arena + 1) % NUM_ARENAS;
        if (pressed & PSP_CTRL_DOWN)  current_arena = (current_arena + NUM_ARENAS - 1) % NUM_ARENAS;
        prev_btns = pad->Buttons;
        return;
    }

    if (game_state == 2 || game_state == 3) {
        if (pressed & PSP_CTRL_START || pressed & PSP_CTRL_CROSS) {
            if (game_state == 2) reset_battle(current_boss + 1, current_arena + 1);
            else reset_battle(current_boss, current_arena);
        }
        prev_btns = pad->Buttons;
        return;
    }

    match_timer += dt;

    /* Ambient floating dust / fire embers */
    if ((rand() % 4) == 0) {
        spawn_particles(((rand() % 200) / 10.0f - 10.0f), 0.5f, ((rand() % 200) / 10.0f - 10.0f), COL_ORANGE, 1, 0.7f, 0.22f);
    }

    if (pressed & PSP_CTRL_RIGHT) {
        show_spell_menu = !show_spell_menu;
        show_item_wheel = 0;
    }
    if (show_spell_menu) {
        if (pressed & PSP_CTRL_UP)    swap_cursor = (swap_cursor + NUM_SPELLS - 1) % NUM_SPELLS;
        if (pressed & PSP_CTRL_DOWN)  swap_cursor = (swap_cursor + 1) % NUM_SPELLS;
        if (pressed & PSP_CTRL_TRIANGLE) swap_slot = 0;
        if (pressed & PSP_CTRL_SQUARE)   swap_slot = 1;
        if (pressed & PSP_CTRL_CIRCLE)   swap_slot = 2;
        if (pressed & PSP_CTRL_CROSS) { P.equipped[swap_slot] = swap_cursor; show_spell_menu = 0; }
        prev_btns = pad->Buttons;
        return;
    }

    if ((pad->Buttons & PSP_CTRL_SQUARE) && !(pad->Buttons & PSP_CTRL_RTRIGGER)) {
        show_item_wheel = 1;
        if (pressed & PSP_CTRL_UP)    item_sel = 0;
        if (pressed & PSP_CTRL_RIGHT) item_sel = 1;
        if (pressed & PSP_CTRL_DOWN)  item_sel = 2;
        if (pressed & PSP_CTRL_CROSS) {
            if (item_sel == 0 && P.potions_imm > 0) { P.potions_imm--; P.immortal_timer = 5.0f; }
            else if (item_sel == 1 && P.potions_boss > 0) { P.potions_boss--; P.boss_immune_timer = 8.0f; }
            else if (item_sel == 2) { P.on_broom = !P.on_broom; if (P.on_broom && P.y < 3.0f) P.y = 3.2f; }
            show_item_wheel = 0;
        }
        prev_btns = pad->Buttons;
        return;
    } else {
        show_item_wheel = 0;
    }

    if (hitstop_frames > 0) { hitstop_frames--; prev_btns = pad->Buttons; return; }

    /* Timers */
    if (P.roll_timer > 0) P.roll_timer -= dt;
    if (P.roll_cd > 0) P.roll_cd -= dt;
    if (P.protego_timer > 0) P.protego_timer -= dt;
    if (P.immortal_timer > 0) P.immortal_timer -= dt;
    if (P.boss_immune_timer > 0) P.boss_immune_timer -= dt;
    if (P.slow_timer > 0) P.slow_timer -= dt;
    if (P.spell_lock_timer > 0) P.spell_lock_timer -= dt;
    if (P.basic_cd > 0) P.basic_cd -= dt;
    if (P.cast_anim > 0) P.cast_anim -= dt * 3.0f;
    if (P.hit_flash > 0) P.hit_flash -= dt;
    if (P.wand_flare > 0) P.wand_flare -= dt;
    for (i = 0; i < 4; i++) if (P.spell_cd[i] > 0) P.spell_cd[i] -= dt;

    if ((pressed & PSP_CTRL_DOWN) && P.potions_heal > 0 && P.hp < P.max_hp) {
        P.potions_heal--;
        P.hp += 45.0f;
        if (P.hp > P.max_hp) P.hp = P.max_hp;
        spawn_particles(P.x, P.y + 1.0f, P.z, COL_GREEN, 12, 3.5f, 0.35f);
    }

    /* Camera / Lock-On */
    if (pad->Buttons & PSP_CTRL_LTRIGGER) {
        if (fabsf(ax) > 0.05f || fabsf(ay) > 0.05f) {
            cam_yaw -= ax * 2.2f * dt;
            cam_pitch += ay * 1.2f * dt;
            if (cam_pitch < 0.04f) cam_pitch = 0.04f;
            if (cam_pitch > 0.65f) cam_pitch = 0.65f;
            P.lock_on = 0;
        } else {
            P.lock_on = 1;
        }
    }

    if (P.lock_on) {
        P.yaw = atan2f(B.x - P.x, B.z - P.z);
        cam_yaw = atan2f(P.x - B.x, P.z - B.z);
    }
    B.yaw = atan2f(P.x - B.x, P.z - B.z);

    /* Movement */
    if (!(pad->Buttons & PSP_CTRL_LTRIGGER)) {
        float spd = P.on_broom ? 11.0f : (P.slow_timer > 0 ? 3.5f : 6.8f);
        if (P.roll_timer > 0) spd = 14.0f;
        P.x += (ax * cosf(cam_yaw) + ay * sinf(cam_yaw)) * spd * dt;
        P.z += (-ax * sinf(cam_yaw) + ay * cosf(cam_yaw)) * spd * dt;
    }

    float bound = 15.0f;
    if (P.x < -bound) P.x = -bound; if (P.x > bound) P.x = bound;
    if (P.z < -bound) P.z = -bound; if (P.z > bound) P.z = bound;

    if (P.on_broom) {
        if (pad->Buttons & PSP_CTRL_CROSS) P.y += 5.0f * dt;
        else if (pad->Buttons & PSP_CTRL_CIRCLE) P.y -= 5.0f * dt;
        if (P.y < 1.5f) P.y = 1.5f;
        if (P.y > 6.5f) P.y = 6.5f;
    } else {
        if ((pressed & PSP_CTRL_CROSS) && !(pad->Buttons & PSP_CTRL_RTRIGGER) && P.on_ground) {
            P.vy = 9.0f;
            P.on_ground = 0;
        }
        P.vy -= 22.0f * dt;
        P.y += P.vy * dt;
        if (P.y <= 0.0f) { P.y = 0.0f; P.vy = 0.0f; P.on_ground = 1; }
    }

    /* Spells / Basic Cast / Dodge / Protego */
    if (pad->Buttons & PSP_CTRL_RTRIGGER) {
        if (pressed & PSP_CTRL_TRIANGLE) cast_spell(0);
        else if (pressed & PSP_CTRL_SQUARE) cast_spell(1);
        else if (pressed & PSP_CTRL_CIRCLE) cast_spell(2);
        else if (pressed & PSP_CTRL_CROSS)  cast_spell(3);
        else if ((pressed & PSP_CTRL_RTRIGGER) && P.basic_cd <= 0.0f) {
            float wx, wy, wz;
            P.basic_cd = 0.30f;
            P.cast_anim = 1.0f;
            P.wand_flare = 0.25f;
            P.flare_col = COL_RED;
            get_wand_tip(&wx, &wy, &wz);
            spawn_beam(wx, wy, wz, B.x, B.y + 1.35f, B.z, COL_RED);
            spawn_proj(1, -1, wx, wy, wz, B.x - wx, (B.y + 1.35f) - wy, B.z - wz, 30.0f, 0.4f, COL_RED);
        }
    } else {
        if ((pressed & PSP_CTRL_CIRCLE) && P.roll_cd <= 0.0f && P.slow_timer <= 0.0f) {
            P.roll_timer = 0.30f;
            P.roll_cd = 0.60f;
            spawn_particles(P.x, P.y + 0.5f, P.z, COL_WHITE, 6, 3.0f, 0.35f);
        }
        if (pressed & PSP_CTRL_TRIANGLE) {
            P.protego_timer = 0.55f;
            P.tri_hold_timer = 0.0f;
        }
        if (pad->Buttons & PSP_CTRL_TRIANGLE) {
            P.tri_hold_timer += dt;
            if (P.tri_hold_timer > 0.42f) {
                float wx, wy, wz;
                get_wand_tip(&wx, &wy, &wz);
                spawn_beam(wx, wy, wz, B.x, B.y + 1.35f, B.z, COL_ORANGE);
                spawn_proj(1, -2, wx, wy, wz, B.x - wx, (B.y + 1.35f) - wy, B.z - wz, 32.0f, 0.5f, COL_ORANGE);
                P.tri_hold_timer = -10.0f;
            }
        }
    }

    /* Boss AI */
    if (B.hit_flash > 0) B.hit_flash -= dt;
    if (B.stun_timer > 0) B.stun_timer -= dt;
    if (B.lift_timer > 0) { B.lift_timer -= dt; B.y = 2.2f; } else { B.y = 0.0f; }
    if (B.freeze_timer > 0) B.freeze_timer -= dt;
    if (B.slow_timer > 0) B.slow_timer -= dt;

    float bdt = (B.slow_timer > 0) ? dt * 0.45f : dt;
    if (B.stun_timer <= 0 && B.freeze_timer <= 0) {
        B.phase_angle += bdt * (0.75f + B.type * 0.2f);
        B.x = sinf(B.phase_angle) * 5.2f;
        B.z = -3.8f + cosf(B.phase_angle * 0.6f) * 2.5f;

        B.shield_timer -= bdt;
        if (B.shield_timer <= 0) { B.shield = (B.shield + 1) % 3; B.shield_timer = 11.0f; }

        B.atk_timer -= bdt;
        if (B.telegraph_timer > 0) {
            B.telegraph_timer -= bdt;
            if (B.telegraph_timer <= 0) {
                spawn_beam(B.x, B.y + 1.5f, B.z, P.x, P.y + 1.1f, P.z, B.telegraph_kind ? COL_RED : COL_YELLOW);
                spawn_proj(0, -3, B.x, B.y + 1.5f, B.z, P.x - B.x, (P.y + 1.0f) - (B.y + 1.5f), P.z - B.z,
                           B.telegraph_kind ? 16.0f : 13.0f, 0.7f, B.telegraph_kind ? COL_RED : COL_YELLOW);
                B.atk_timer = 2.1f - B.type * 0.15f;
            }
        } else if (B.atk_timer <= 0) {
            B.telegraph_kind = (rand() % 3 == 0) ? 1 : 0;
            B.telegraph_timer = 0.85f;
        }

        B.special_timer -= bdt;
        if (B.special_timer <= 0) {
            B.special_timer = 12.0f;
            spawn_particles(B.x, B.y + 1.8f, B.z, COL_PURPLE, 18, 5.5f, 0.55f);
            if (P.boss_immune_timer <= 0 && !P.on_broom) {
                if (B.type == 0) P.spell_lock_timer = 4.0f;
                else if (B.type == 1) { P.hp -= 16.0f; P.hit_flash = 0.3f; }
                else if (B.type == 2) { P.lock_on = 0; P.hp -= 12.0f; }
                else P.slow_timer = 4.0f;
            }
        }
    }

    /* Projectiles */
    for (i = 0; i < MAX_PROJ; i++) {
        if (!projs[i].active) continue;
        projs[i].x += projs[i].vx * dt;
        projs[i].y += projs[i].vy * dt;
        projs[i].z += projs[i].vz * dt;
        projs[i].life -= dt;
        if (projs[i].life <= 0) { projs[i].active = 0; continue; }

        if (projs[i].from_player) {
            dx = projs[i].x - B.x; dz = projs[i].z - B.z;
            dist = sqrtf(dx * dx + dz * dz);
            if (dist < 1.8f) {
                float dmg = 11.0f;
                int s = projs[i].spell_idx;
                if (s >= 0) {
                    const SpellDef *sd = &SPELLS[s];
                    dmg = sd->damage;
                    if (B.shield == (int)sd->cat) {
                        B.shield = -1; B.stun_timer = 2.2f; hitstop_frames = 3;
                        spawn_particles(B.x, B.y + 1.5f, B.z, sd->color, 18, 6.0f, 0.55f);
                    }
                    if (s == 0) B.lift_timer = 2.5f;
                    if (s == 6) B.freeze_timer = 2.5f;
                    if (s == 9) B.slow_timer = 4.0f;
                } else if (s == -2) { B.stun_timer = 1.6f; dmg = 14.0f; }
                if (B.shield != -1) dmg *= 0.4f;
                if (B.freeze_timer > 0) dmg *= 1.4f;
                B.hp -= dmg;
                B.hit_flash = 0.18f;
                combo_count++;
                spawn_particles(B.x, B.y + 1.5f, B.z, projs[i].color, 12, 5.0f, 0.45f);
                projs[i].active = 0;
                if (B.hp <= 0) { B.hp = 0; game_state = 2; }
            }
        } else {
            dx = projs[i].x - P.x; dz = projs[i].z - P.z;
            float dy = projs[i].y - (P.y + 1.0f);
            if (sqrtf(dx * dx + dy * dy + dz * dz) < 1.1f) {
                if (P.immortal_timer > 0 || P.roll_timer > 0) {
                    spawn_particles(P.x, P.y + 1.0f, P.z, COL_CYAN, 8, 3.0f, 0.35f);
                } else if (P.protego_timer > 0 && !B.telegraph_kind) {
                    spawn_particles(P.x, P.y + 1.2f, P.z, COL_YELLOW, 12, 4.0f, 0.45f);
                    spawn_beam(P.x, P.y + 1.3f, P.z, B.x, B.y + 1.3f, B.z, COL_YELLOW);
                    spawn_proj(1, -2, P.x, P.y + 1.3f, P.z, B.x - P.x, 0.2f, B.z - P.z, 30.0f, 0.5f, COL_YELLOW);
                } else {
                    P.hp -= 14.0f; P.hit_flash = 0.25f; combo_count = 0;
                    spawn_particles(P.x, P.y + 1.0f, P.z, COL_RED, 10, 4.0f, 0.4f);
                    if (P.hp <= 0) { P.hp = 0; game_state = 3; }
                }
                projs[i].active = 0;
            }
        }
    }

    for (i = 0; i < MAX_BEAMS; i++) {
        if (beams[i].active) {
            beams[i].life -= dt;
            if (beams[i].life <= 0) beams[i].active = 0;
        }
    }

    for (i = 0; i < MAX_PART; i++) {
        if (!parts[i].active) continue;
        parts[i].x += parts[i].vx * dt;
        parts[i].y += parts[i].vy * dt;
        parts[i].z += parts[i].vz * dt;
        parts[i].life -= dt;
        if (parts[i].life <= 0) parts[i].active = 0;
    }

    prev_btns = pad->Buttons;
}

static void render_scene(void) {
    int i;
    float wx, wy, wz;
    unsigned int fog = ARENA_FOG[current_arena];

    sceGuClearColor(fog);
    sceGuClearDepth(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);

    /* Atmospheric fog matching Picture 2 mood */
    sceGuEnable(GU_FOG);
    sceGuFog(9.0f, 34.0f, fog);

    /* Over-the-shoulder Hogwarts Legacy camera framing */
    sceGumMatrixMode(GU_PROJECTION);
    sceGumLoadIdentity();
    sceGumPerspective(54.0f, 16.0f / 9.0f, 0.4f, 60.0f);

    float sx = sinf(cam_yaw), cz = cosf(cam_yaw);
    float right_x = cz, right_z = -sx;
    ScePspFVector3 eye = {
        P.x + sx * 4.4f - right_x * 1.15f,
        P.y + 2.05f + cam_pitch * 2.2f,
        P.z + cz * 4.4f - right_z * 1.15f
    };
    ScePspFVector3 target = {
        P.lock_on ? (B.x * 0.62f + P.x * 0.38f) : (P.x - sx * 6.0f),
        P.y + 1.35f,
        P.lock_on ? (B.z * 0.62f + P.z * 0.38f) : (P.z - cz * 6.0f)
    };
    ScePspFVector3 up = { 0, 1, 0 };

    sceGumMatrixMode(GU_VIEW);
    sceGumLoadIdentity();
    sceGumLookAt(&eye, &target, &up);

    /* 1. Textured damp cobblestone floor */
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    sceGuTexImage(0, 128, 128, 128, tex_stone);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexWrap(GU_REPEAT, GU_REPEAT);

    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();
    ScePspFVector3 fp = { 0, -0.2f, 0 };
    sceGumTranslate(&fp);
    draw_tex_box(36.0f, 0.4f, 36.0f, ARENA_TINT[current_arena], 9.0f, 9.0f);

    /* 2. Wooden arena fencing, posts, barrels & crates */
    sceGuTexImage(0, 64, 64, 64, tex_wood);
    for (i = 0; i < 6; i++) {
        float px = -12.5f + i * 5.0f;
        /* Back railing posts */
        sceGumLoadIdentity();
        ScePspFVector3 pp = { px, 1.3f, -11.5f };
        sceGumTranslate(&pp);
        draw_tex_box(0.55f, 2.8f, 0.55f, COL_WHITE, 1.0f, 2.0f);
        /* Barrels */
        if (i % 2 == 0) {
            sceGumLoadIdentity();
            ScePspFVector3 br = { px + 1.5f, 0.7f, -9.8f };
            sceGumTranslate(&br);
            draw_tex_box(0.95f, 1.4f, 0.95f, 0xFFBBBBCC, 1.0f, 1.0f);
        }
    }
    /* Horizontal wooden beams */
    sceGumLoadIdentity();
    ScePspFVector3 rb1 = { 0.0f, 1.8f, -11.5f };
    sceGumTranslate(&rb1);
    draw_tex_box(28.0f, 0.35f, 0.35f, COL_WHITE, 8.0f, 1.0f);

    sceGumLoadIdentity();
    ScePspFVector3 rb2 = { 0.0f, 0.8f, -11.5f };
    sceGumTranslate(&rb2);
    draw_tex_box(28.0f, 0.35f, 0.35f, COL_WHITE, 8.0f, 1.0f);

    sceGuDisable(GU_TEXTURE_2D);

    /* 3. Articulated Player Wizard & Boss */
    draw_wizard_player();
    draw_boss_model();

    /* 4. Additive-blended glowing effects (beams, flares, embers, torches) */
    sceGuDisable(GU_FOG);
    sceGuDepthMask(GU_TRUE);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE, 0, 0);

    /* Jagged lightning spell beams */
    for (i = 0; i < MAX_BEAMS; i++) {
        if (beams[i].active) {
            draw_jagged_beam(&beams[i], beams[i].life / beams[i].max_life);
        }
    }

    /* Soft glow sprites */
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexImage(0, 32, 32, 32, tex_glow);
    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();

    /* Warm flickering torch flames on arena posts */
    for (i = 0; i < 4; i++) {
        float tx = -9.5f + i * 6.3f;
        float fl = 1.6f + sinf(global_time * 12.0f + i * 2.1f) * 0.35f;
        draw_glow_sprite(tx, 2.9f, -11.0f, fl, 0xCC2277FF, cam_yaw);
        draw_glow_sprite(tx, 2.9f, -11.0f, fl * 0.5f, 0xFF88DDFF, cam_yaw);
    }

    /* Wand tip flare */
    if (P.wand_flare > 0) {
        get_wand_tip(&wx, &wy, &wz);
        draw_glow_sprite(wx, wy, wz, 2.4f * (P.wand_flare / 0.3f), P.flare_col, cam_yaw);
        draw_glow_sprite(wx, wy, wz, 1.0f * (P.wand_flare / 0.3f), COL_WHITE, cam_yaw);
    }

    /* Glowing boss telegraph halo */
    if (B.telegraph_timer > 0) {
        draw_glow_sprite(B.x, B.y + 2.4f, B.z, 2.2f, B.telegraph_kind ? COL_RED : COL_YELLOW, cam_yaw);
    }

    /* Projectiles & Particles */
    for (i = 0; i < MAX_PROJ; i++) {
        if (projs[i].active)
            draw_glow_sprite(projs[i].x, projs[i].y, projs[i].z, projs[i].radius * 2.2f, projs[i].color, cam_yaw);
    }
    for (i = 0; i < MAX_PART; i++) {
        if (parts[i].active) {
            unsigned int a = (unsigned int)((parts[i].life / parts[i].max_life) * 255.0f) << 24;
            draw_glow_sprite(parts[i].x, parts[i].y, parts[i].z, parts[i].size, a | (parts[i].color & 0x00FFFFFF), cam_yaw);
        }
    }

    sceGuDisable(GU_TEXTURE_2D);
    sceGuDisable(GU_BLEND);
    sceGuDepthMask(GU_FALSE);

    /* 5. Hogwarts-Style 2D Retro PSP HUD */
    if (game_state == 1) {
        /* Top-center sleek Boss HP bar */
        draw_rect2d(140, 14, 200, 6, COL_DARK);
        draw_rect2d(141, 15, (B.hp / B.max_hp) * 198.0f, 4, COL_RED);

        /* Bottom-left circular-style minimap */
        draw_diamond2d(46, 228, 30, 0xCC111114);
        draw_diamond2d(46, 228, 28, 0xCC222228);
        /* Player dot + Boss dot on minimap */
        draw_rect2d(44 + P.x * 1.1f, 226 + P.z * 1.1f, 4, 4, COL_CYAN);
        draw_rect2d(44 + B.x * 1.1f, 226 + B.z * 1.1f, 4, 4, COL_RED);

        /* Bottom-right 4 Diamond Spell Slots (R + Face) */
        const float dx[4] = { 422, 398, 446, 422 };
        const float dy[4] = { 196, 220, 220, 244 };
        for (i = 0; i < 4; i++) {
            unsigned int sc = P.spell_cd[i] > 0 ? COL_GRAY : SPELLS[P.equipped[i]].color;
            draw_diamond2d(dx[i], dy[i], 15.0f, COL_DARK);
            draw_diamond2d(dx[i], dy[i], 13.0f, sc);
            draw_diamond2d(dx[i], dy[i], 9.0f, 0xFF1A1818);
            draw_diamond2d(dx[i], dy[i], 5.0f, sc);
        }

        /* Player Health Bar under diamonds */
        draw_rect2d(320, 256, 138, 6, COL_DARK);
        draw_rect2d(321, 257, (P.hp / P.max_hp) * 136.0f, 4, COL_GREEN);

        /* Enemy Lock-On X Reticle */
        if (P.lock_on) {
            draw_rect2d(296, 118, 10, 2, COL_GREEN);
            draw_rect2d(300, 114, 2, 10, COL_GREEN);
        }
    }
}

int main(int argc, char *argv[]) {
    SceCtrlData pad;
    void *fbp0 = (void *)0;
    void *fbp1 = (void *)(BUF_WIDTH * SCR_HEIGHT * 4);
    void *zbp  = (void *)(BUF_WIDTH * SCR_HEIGHT * 8);
    int fb_idx = 0;

    setup_callbacks();
    generate_textures();

    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    pspDebugScreenInit();

    sceGuInit();
    sceGuStart(GU_DIRECT, gu_list);
    sceGuDrawBuffer(GU_PSM_8888, fbp0, BUF_WIDTH);
    sceGuDispBuffer(SCR_WIDTH, SCR_HEIGHT, fbp1, BUF_WIDTH);
    sceGuDepthBuffer(zbp, BUF_WIDTH);
    sceGuOffset(2048 - (SCR_WIDTH / 2), 2048 - (SCR_HEIGHT / 2));
    sceGuViewport(2048, 2048, SCR_WIDTH, SCR_HEIGHT);
    sceGuDepthRange(65535, 0);
    sceGuScissor(0, 0, SCR_WIDTH, SCR_HEIGHT);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuFrontFace(GU_CCW);
    sceGuEnable(GU_CULL_FACE);
    sceGuShadeModel(GU_SMOOTH);
    sceGuFinish();
    sceGuSync(0, 0);

    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);

    while (running) {
        sceCtrlReadBufferPositive(&pad, 1);
        update_game(&pad, 1.0f / 60.0f);

        sceGuStart(GU_DIRECT, gu_list);
        render_scene();
        sceGuFinish();
        sceGuSync(0, 0);

        pspDebugScreenSetOffset(fb_idx ? (BUF_WIDTH * SCR_HEIGHT * 4) : 0);
        pspDebugScreenSetTextColor(0xFFFFFFFF);

        if (game_state == 0) {
            pspDebugScreenSetXY(18, 8);
            pspDebugScreenPrintf("=== MAGIC DUEL PSP ===");
            pspDebugScreenSetXY(14, 12);
            pspDebugScreenPrintf("Boss  (L/R): %s", BOSS_NAMES[current_boss]);
            pspDebugScreenSetXY(14, 14);
            pspDebugScreenPrintf("Arena (U/D): %s", ARENA_NAMES[current_arena]);
            pspDebugScreenSetXY(16, 18);
            pspDebugScreenPrintf("Press START or X to Duel");
        } else if (game_state == 1) {
            pspDebugScreenSetXY(21, 1);
            pspDebugScreenPrintf("%s", BOSS_NAMES[current_boss]);
            pspDebugScreenSetXY(26, 3);
            pspDebugScreenPrintf("%02d:%02d", (int)(match_timer / 60), (int)match_timer % 60);
            if (combo_count > 1) {
                pspDebugScreenSetXY(44, 29);
                pspDebugScreenPrintf("Combo x%d", combo_count);
            }
            if (show_item_wheel) {
                pspDebugScreenSetXY(18, 11);
                pspDebugScreenPrintf("[ITEM WHEEL - X Use]");
                pspDebugScreenSetXY(18, 13);
                pspDebugScreenPrintf("%s Immortality (%d)", item_sel == 0 ? ">" : " ", P.potions_imm);
                pspDebugScreenSetXY(18, 14);
                pspDebugScreenPrintf("%s Boss Immune (%d)", item_sel == 1 ? ">" : " ", P.potions_boss);
                pspDebugScreenSetXY(18, 15);
                pspDebugScreenPrintf("%s Flying Broom (%s)", item_sel == 2 ? ">" : " ", P.on_broom ? "ON" : "OFF");
            } else if (show_spell_menu) {
                pspDebugScreenSetXY(14, 9);
                pspDebugScreenPrintf("[SWAP SPELLS - X Equip Slot %d]", swap_slot);
                pspDebugScreenSetXY(14, 11);
                pspDebugScreenPrintf("Pick: %s (U/D)", SPELLS[swap_cursor].name);
            }
        } else if (game_state == 2) {
            pspDebugScreenSetXY(20, 13);
            pspDebugScreenPrintf("VICTORY! Next Boss: X");
        } else {
            pspDebugScreenSetXY(21, 13);
            pspDebugScreenPrintf("DEFEATED! Retry: X");
        }

        sceDisplayWaitVblankStart();
        sceGuSwapBuffers();
        fb_idx ^= 1;
    }

    sceGuTerm();
    sceKernelExitGame();
    return 0;
}
