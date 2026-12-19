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

PSP_MODULE_INFO("MagicDuelPSP", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);

#define BUF_WIDTH  (512)
#define SCR_WIDTH  (480)
#define SCR_HEIGHT (272)
#define PI         (3.14159265f)

#define MAX_PROJ   32
#define MAX_PART   64
#define NUM_SPELLS 11
#define NUM_BOSSES 4
#define NUM_ARENAS 4

/* Colors are ABGR (0xAABBGGRR) on PSP GU_COLOR_8888 */
#define COL_RED    0xFF3333FF
#define COL_YELLOW 0xFF22DDFF
#define COL_PURPLE 0xFFFF44CC
#define COL_BLUE   0xFFFF9922
#define COL_GREEN  0xFF44DD44
#define COL_WHITE  0xFFFFFFFF
#define COL_GRAY   0xFF666666
#define COL_DARK   0xFF1A1A1A
#define COL_CYAN   0xFFFFFF44
#define COL_ORANGE 0xFF2288FF

static unsigned int __attribute__((aligned(16))) gu_list[262144];
static int running = 1;

typedef struct {
    unsigned int color;
    float x, y, z;
} Vtx3D;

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
    { "Levioso",   CAT_YELLOW, 12.0f, 1.8f, 18.0f, COL_YELLOW }, /* 0 */
    { "Accio",     CAT_PURPLE, 10.0f, 2.0f, 22.0f, COL_PURPLE }, /* 1 */
    { "Incendio",  CAT_RED,    24.0f, 2.2f,  9.0f, COL_ORANGE }, /* 2 */
    { "Confringo", CAT_RED,    26.0f, 2.5f, 20.0f, COL_RED    }, /* 3 */
    { "Expelliarm",CAT_RED,    18.0f, 2.4f, 24.0f, COL_RED    }, /* 4 */
    { "Depulso",   CAT_PURPLE, 16.0f, 2.0f, 20.0f, COL_PURPLE }, /* 5 */
    { "Glacius",   CAT_YELLOW, 14.0f, 2.8f, 20.0f, COL_CYAN   }, /* 6 */
    { "Diffindo",  CAT_RED,    22.0f, 2.2f, 28.0f, COL_RED    }, /* 7 */
    { "Bombarda",  CAT_RED,    38.0f, 4.0f, 16.0f, COL_ORANGE }, /* 8 */
    { "Arresto",   CAT_YELLOW, 10.0f, 3.0f, 22.0f, COL_YELLOW }, /* 9 */
    { "Descendo",  CAT_PURPLE, 22.0f, 2.6f, 18.0f, COL_PURPLE }  /* 10 */
};

static const char *BOSS_NAMES[NUM_BOSSES] = {
    "Dark Wizard Duelist",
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
    0xFF282018, 0xFF182414, 0xFF3A342A, 0xFF2A1810
};

static const unsigned int ARENA_FLOOR[NUM_ARENAS] = {
    0xFF3A4455, 0xFF223B26, 0xFF555558, 0xFF352822
};

typedef struct {
    int active;
    int from_player;
    int spell_idx; /* -1 = basic, -2 = stupefy, -3 = boss */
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
    float life;
    unsigned int color;
} Particle;

typedef struct {
    float x, y, z;
    float vx, vy, vz;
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
    float hit_flash;
    int on_ground;
    int on_broom;
    int potions_heal;
    int potions_imm;
    int potions_boss;
    int lock_on;
    int equipped[4]; /* 0:Tri, 1:Sq, 2:O, 3:X */
    float spell_cd[4];
} Player;

typedef struct {
    int type;
    float x, y, z;
    float hp, max_hp;
    int shield; /* -1 none, 0 red, 1 yellow, 2 purple */
    float shield_timer;
    float atk_timer;
    float telegraph_timer;
    int telegraph_kind; /* 0 = parryable, 1 = unblockable/dodge */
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

static float cam_yaw = 0.0f;
static float cam_pitch = 0.35f;
static int current_arena = 0;
static int current_boss = 0;
static int game_state = 0; /* 0=title, 1=play, 2=win, 3=lose */
static int show_item_wheel = 0;
static int show_spell_menu = 0;
static int item_sel = 0;
static int swap_slot = 0;
static int swap_cursor = 0;
static unsigned int prev_btns = 0;
static int hitstop_frames = 0;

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

static void spawn_particles(float x, float y, float z, unsigned int color, int count) {
    int i, spawned = 0;
    for (i = 0; i < MAX_PART && spawned < count; i++) {
        if (!parts[i].active) {
            parts[i].active = 1;
            parts[i].x = x; parts[i].y = y; parts[i].z = z;
            parts[i].vx = ((rand() % 100) / 50.0f - 1.0f) * 6.0f;
            parts[i].vy = ((rand() % 100) / 100.0f) * 5.0f + 1.0f;
            parts[i].vz = ((rand() % 100) / 50.0f - 1.0f) * 6.0f;
            parts[i].life = 0.45f + ((rand() % 100) / 300.0f);
            parts[i].color = color;
            spawned++;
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

static void reset_battle(int boss_idx, int arena_idx) {
    int i;
    current_boss = boss_idx % NUM_BOSSES;
    current_arena = arena_idx % NUM_ARENAS;

    memset(&P, 0, sizeof(P));
    P.x = 0.0f; P.y = 0.0f; P.z = 11.0f;
    P.hp = P.max_hp = 100.0f;
    P.on_ground = 1;
    P.potions_heal = 3;
    P.potions_imm = 2;
    P.potions_boss = 2;
    P.lock_on = 1;
    P.equipped[0] = 0; /* Tri: Levioso */
    P.equipped[1] = 1; /* Sq:  Accio */
    P.equipped[2] = 2; /* O:   Incendio */
    P.equipped[3] = 3; /* X:   Confringo */

    memset(&B, 0, sizeof(B));
    B.type = current_boss;
    B.x = 0.0f; B.y = 0.0f; B.z = -9.0f;
    B.hp = B.max_hp = 260.0f + current_boss * 80.0f;
    B.shield = current_boss % 3;
    B.shield_timer = 10.0f;
    B.atk_timer = 1.8f;
    B.special_timer = 9.0f;

    for (i = 0; i < MAX_PROJ; i++) projs[i].active = 0;
    for (i = 0; i < MAX_PART; i++) parts[i].active = 0;
    cam_yaw = 0.0f;
    cam_pitch = 0.30f;
    show_item_wheel = 0;
    show_spell_menu = 0;
    game_state = 1;
}

static void draw_box(float w, float h, float d, unsigned int col) {
    float hw = w * 0.5f, hh = h * 0.5f, hd = d * 0.5f;
    Vtx3D *v = (Vtx3D *)sceGuGetMemory(36 * sizeof(Vtx3D));
    unsigned int c_top = col;
    unsigned int c_side = ((col & 0xFEFEFE) >> 1) | 0xFF000000;
    unsigned int c_dark = col;
    Vtx3D data[36] = {
        /* Front */
        {col,-hw,-hh, hd},{col, hw,-hh, hd},{col, hw, hh, hd},
        {col,-hw,-hh, hd},{col, hw, hh, hd},{col,-hw, hh, hd},
        /* Back */
        {c_side, hw,-hh,-hd},{c_side,-hw,-hh,-hd},{c_side,-hw, hh,-hd},
        {c_side, hw,-hh,-hd},{c_side,-hw, hh,-hd},{c_side, hw, hh,-hd},
        /* Top */
        {c_top,-hw, hh, hd},{c_top, hw, hh, hd},{c_top, hw, hh,-hd},
        {c_top,-hw, hh, hd},{c_top, hw, hh,-hd},{c_top,-hw, hh,-hd},
        /* Bottom */
        {c_dark,-hw,-hh,-hd},{c_dark, hw,-hh,-hd},{c_dark, hw,-hh, hd},
        {c_dark,-hw,-hh,-hd},{c_dark, hw,-hh, hd},{c_dark,-hw,-hh, hd},
        /* Right */
        {c_side, hw,-hh, hd},{c_side, hw,-hh,-hd},{c_side, hw, hh,-hd},
        {c_side, hw,-hh, hd},{c_side, hw, hh,-hd},{c_side, hw, hh, hd},
        /* Left */
        {c_side,-hw,-hh,-hd},{c_side,-hw,-hh, hd},{c_side,-hw, hh, hd},
        {c_side,-hw,-hh,-hd},{c_side,-hw, hh, hd},{c_side,-hw, hh,-hd},
    };
    memcpy(v, data, sizeof(data));
    sceGumDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, 36, NULL, v);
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

static void cast_spell(int slot) {
    int s = P.equipped[slot];
    const SpellDef *sd = &SPELLS[s];
    if (P.spell_lock_timer > 0.0f || P.spell_cd[slot] > 0.0f) return;
    P.spell_cd[slot] = sd->cooldown;
    spawn_proj(1, s, P.x, P.y + 1.3f, P.z, B.x - P.x, (B.y + 1.6f) - (P.y + 1.3f), B.z - P.z, sd->speed, 0.55f, sd->color);
    spawn_particles(P.x, P.y + 1.3f, P.z, sd->color, 6);
}

static void update_game(SceCtrlData *pad, float dt) {
    unsigned int pressed = pad->Buttons & ~prev_btns;
    float ax = ((float)pad->Lx - 128.0f) / 128.0f;
    float ay = ((float)pad->Ly - 128.0f) / 128.0f;
    int i;
    float dx, dz, dist;

    if (fabsf(ax) < 0.18f) ax = 0.0f;
    if (fabsf(ay) < 0.18f) ay = 0.0f;

    if (game_state == 0) {
        if (pressed & PSP_CTRL_START || pressed & PSP_CTRL_CROSS) {
            reset_battle(current_boss, current_arena);
        }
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

    /* D-Pad Right: Toggle Spell Swap Menu */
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
        if (pressed & PSP_CTRL_CROSS) {
            P.equipped[swap_slot] = swap_cursor;
            show_spell_menu = 0;
        }
        prev_btns = pad->Buttons;
        return;
    }

    /* Square (Hold): Item Select Wheel (when R not held) */
    if ((pad->Buttons & PSP_CTRL_SQUARE) && !(pad->Buttons & PSP_CTRL_RTRIGGER)) {
        show_item_wheel = 1;
        if (pressed & PSP_CTRL_UP)    item_sel = 0;
        if (pressed & PSP_CTRL_RIGHT) item_sel = 1;
        if (pressed & PSP_CTRL_DOWN)  item_sel = 2;
        if (pressed & PSP_CTRL_CROSS) {
            if (item_sel == 0 && P.potions_imm > 0) { P.potions_imm--; P.immortal_timer = 5.0f; spawn_particles(P.x, P.y + 1.0f, P.z, COL_CYAN, 14); }
            else if (item_sel == 1 && P.potions_boss > 0) { P.potions_boss--; P.boss_immune_timer = 8.0f; spawn_particles(P.x, P.y + 1.0f, P.z, COL_YELLOW, 14); }
            else if (item_sel == 2) { P.on_broom = !P.on_broom; if (P.on_broom && P.y < 3.0f) P.y = 3.5f; }
            show_item_wheel = 0;
        }
        prev_btns = pad->Buttons;
        return;
    } else {
        show_item_wheel = 0;
    }

    if (hitstop_frames > 0) {
        hitstop_frames--;
        prev_btns = pad->Buttons;
        return;
    }

    /* Timers */
    if (P.roll_timer > 0) P.roll_timer -= dt;
    if (P.roll_cd > 0) P.roll_cd -= dt;
    if (P.protego_timer > 0) P.protego_timer -= dt;
    if (P.immortal_timer > 0) P.immortal_timer -= dt;
    if (P.boss_immune_timer > 0) P.boss_immune_timer -= dt;
    if (P.slow_timer > 0) P.slow_timer -= dt;
    if (P.spell_lock_timer > 0) P.spell_lock_timer -= dt;
    if (P.basic_cd > 0) P.basic_cd -= dt;
    if (P.hit_flash > 0) P.hit_flash -= dt;
    for (i = 0; i < 4; i++) if (P.spell_cd[i] > 0) P.spell_cd[i] -= dt;

    /* D-Pad Down: Wiggenweld Potion */
    if ((pressed & PSP_CTRL_DOWN) && P.potions_heal > 0 && P.hp < P.max_hp) {
        P.potions_heal--;
        P.hp += 45.0f;
        if (P.hp > P.max_hp) P.hp = P.max_hp;
        spawn_particles(P.x, P.y + 1.0f, P.z, COL_GREEN, 12);
    }

    /* L Trigger: Manual Look or Lock-On */
    if (pad->Buttons & PSP_CTRL_LTRIGGER) {
        if (fabsf(ax) > 0.05f || fabsf(ay) > 0.05f) {
            cam_yaw -= ax * 2.4f * dt;
            cam_pitch += ay * 1.4f * dt;
            if (cam_pitch < 0.08f) cam_pitch = 0.08f;
            if (cam_pitch > 0.9f) cam_pitch = 0.9f;
            P.lock_on = 0;
        } else {
            P.lock_on = 1;
        }
    }

    if (P.lock_on) {
        float target_yaw = atan2f(B.x - P.x, B.z - P.z) + PI;
        cam_yaw = target_yaw;
        P.yaw = atan2f(B.x - P.x, B.z - P.z);
    }

    /* Movement (when not holding L for camera look) */
    if (!(pad->Buttons & PSP_CTRL_LTRIGGER)) {
        float spd = P.on_broom ? 11.5f : (P.slow_timer > 0 ? 3.5f : 7.0f);
        if (P.roll_timer > 0) spd = 14.5f;
        float mx = (ax * cosf(cam_yaw) + ay * sinf(cam_yaw)) * spd;
        float mz = (-ax * sinf(cam_yaw) + ay * cosf(cam_yaw)) * spd;
        P.x += mx * dt;
        P.z += mz * dt;
    }

    /* Arena boundary */
    float bound = 17.5f;
    if (P.x < -bound) P.x = -bound; if (P.x > bound) P.x = bound;
    if (P.z < -bound) P.z = -bound; if (P.z > bound) P.z = bound;

    /* Jump / Gravity / Flying Broom */
    if (P.on_broom) {
        if (pad->Buttons & PSP_CTRL_CROSS) P.y += 5.5f * dt;
        else if (pad->Buttons & PSP_CTRL_CIRCLE) P.y -= 5.5f * dt;
        if (P.y < 1.5f) P.y = 1.5f;
        if (P.y > 7.5f) P.y = 7.5f;
        P.on_ground = 0;
    } else {
        if ((pressed & PSP_CTRL_CROSS) && !(pad->Buttons & PSP_CTRL_RTRIGGER) && P.on_ground) {
            P.vy = 9.5f;
            P.on_ground = 0;
        }
        P.vy -= 22.0f * dt;
        P.y += P.vy * dt;
        if (P.y <= 0.0f) { P.y = 0.0f; P.vy = 0.0f; P.on_ground = 1; }
    }

    /* R + Face Buttons OR R Basic Cast */
    if (pad->Buttons & PSP_CTRL_RTRIGGER) {
        if (pressed & PSP_CTRL_TRIANGLE) cast_spell(0);
        else if (pressed & PSP_CTRL_SQUARE) cast_spell(1);
        else if (pressed & PSP_CTRL_CIRCLE) cast_spell(2);
        else if (pressed & PSP_CTRL_CROSS)  cast_spell(3);
        else if ((pressed & PSP_CTRL_RTRIGGER) && P.basic_cd <= 0.0f) {
            P.basic_cd = 0.35f;
            spawn_proj(1, -1, P.x, P.y + 1.3f, P.z, B.x - P.x, (B.y + 1.6f) - (P.y + 1.3f), B.z - P.z, 26.0f, 0.35f, COL_ORANGE);
        }
    } else {
        /* O: Dodge Roll */
        if ((pressed & PSP_CTRL_CIRCLE) && P.roll_cd <= 0.0f && P.slow_timer <= 0.0f) {
            P.roll_timer = 0.32f;
            P.roll_cd = 0.65f;
            spawn_particles(P.x, P.y + 0.5f, P.z, COL_WHITE, 6);
        }
        /* Triangle Tap = Protego, Hold = Stupefy */
        if (pressed & PSP_CTRL_TRIANGLE) {
            P.protego_timer = 0.55f;
            P.tri_hold_timer = 0.0f;
        }
        if (pad->Buttons & PSP_CTRL_TRIANGLE) {
            P.tri_hold_timer += dt;
            if (P.tri_hold_timer > 0.45f) {
                spawn_proj(1, -2, P.x, P.y + 1.3f, P.z, B.x - P.x, (B.y + 1.6f) - (P.y + 1.3f), B.z - P.z, 28.0f, 0.5f, COL_RED);
                P.tri_hold_timer = -10.0f;
            }
        }
    }

    /* Boss AI */
    if (B.hit_flash > 0) B.hit_flash -= dt;
    if (B.stun_timer > 0) B.stun_timer -= dt;
    if (B.lift_timer > 0) { B.lift_timer -= dt; B.y = 2.6f; } else { B.y = 0.0f; }
    if (B.freeze_timer > 0) B.freeze_timer -= dt;
    if (B.slow_timer > 0) B.slow_timer -= dt;

    float bdt = (B.slow_timer > 0) ? dt * 0.45f : dt;
    if (B.stun_timer <= 0 && B.freeze_timer <= 0) {
        B.phase_angle += bdt * (0.9f + B.type * 0.25f);
        B.x = sinf(B.phase_angle) * 8.0f;
        B.z = -6.0f + cosf(B.phase_angle * 0.7f) * 4.0f;

        B.shield_timer -= bdt;
        if (B.shield_timer <= 0) {
            B.shield = (B.shield + 1) % 3;
            B.shield_timer = 12.0f;
        }

        B.atk_timer -= bdt;
        if (B.telegraph_timer > 0) {
            B.telegraph_timer -= bdt;
            if (B.telegraph_timer <= 0) {
                spawn_proj(0, -3, B.x, B.y + 1.8f, B.z, P.x - B.x, (P.y + 1.0f) - (B.y + 1.8f), P.z - B.z,
                           B.telegraph_kind ? 15.0f : 12.0f, B.telegraph_kind ? 0.85f : 0.6f,
                           B.telegraph_kind ? COL_RED : COL_YELLOW);
                B.atk_timer = 2.0f - B.type * 0.15f;
            }
        } else if (B.atk_timer <= 0) {
            B.telegraph_kind = (rand() % 3 == 0) ? 1 : 0;
            B.telegraph_timer = 0.85f;
        }

        /* Signature Boss Special Power */
        B.special_timer -= bdt;
        if (B.special_timer <= 0) {
            B.special_timer = 11.0f;
            spawn_particles(B.x, B.y + 2.0f, B.z, COL_PURPLE, 20);
            if (P.boss_immune_timer <= 0 && !P.on_broom) {
                if (B.type == 0) P.spell_lock_timer = 4.0f;       /* Dark Wizard: locks spell wheel */
                else if (B.type == 1) { P.hp -= 18.0f; P.hit_flash = 0.3f; } /* Troll: shockwave */
                else if (B.type == 2) { P.lock_on = 0; P.hp -= 12.0f; }      /* Guardian: Ancient dome */
                else P.slow_timer = 4.5f;                          /* Acromantula: web-mist */
            }
        }
    }

    /* Projectiles Update & Collisions */
    for (i = 0; i < MAX_PROJ; i++) {
        if (!projs[i].active) continue;
        projs[i].x += projs[i].vx * dt;
        projs[i].y += projs[i].vy * dt;
        projs[i].z += projs[i].vz * dt;
        projs[i].life -= dt;
        if (projs[i].life <= 0) { projs[i].active = 0; continue; }

        if (projs[i].from_player) {
            dx = projs[i].x - B.x;
            dz = projs[i].z - B.z;
            dist = sqrtf(dx * dx + dz * dz);
            if (dist < 1.9f) {
                float dmg = 10.0f;
                int s = projs[i].spell_idx;
                if (s >= 0) {
                    const SpellDef *sd = &SPELLS[s];
                    dmg = sd->damage;
                    if (B.shield == (int)sd->cat) {
                        B.shield = -1;
                        B.stun_timer = 2.0f;
                        hitstop_frames = 3;
                        spawn_particles(B.x, B.y + 1.8f, B.z, sd->color, 18);
                    }
                    if (s == 0) B.lift_timer = 2.5f;
                    if (s == 6) B.freeze_timer = 2.5f;
                    if (s == 9) B.slow_timer = 4.0f;
                    if (s == 10 && B.lift_timer > 0) { B.lift_timer = 0; dmg *= 1.8f; }
                } else if (s == -2) {
                    B.stun_timer = 1.6f;
                    dmg = 12.0f;
                }
                if (B.shield != -1) dmg *= 0.35f;
                if (B.freeze_timer > 0) dmg *= 1.4f;
                B.hp -= dmg;
                B.hit_flash = 0.16f;
                spawn_particles(projs[i].x, projs[i].y, projs[i].z, projs[i].color, 10);
                projs[i].active = 0;
                if (B.hp <= 0) { B.hp = 0; game_state = 2; }
            }
        } else {
            dx = projs[i].x - P.x;
            dz = projs[i].z - P.z;
            float dy = projs[i].y - (P.y + 1.0f);
            dist = sqrtf(dx * dx + dy * dy + dz * dz);
            if (dist < 1.15f + projs[i].radius * 0.5f) {
                if (P.immortal_timer > 0 || P.roll_timer > 0) {
                    spawn_particles(P.x, P.y + 1.0f, P.z, COL_CYAN, 8);
                } else if (P.protego_timer > 0 && !B.telegraph_kind) {
                    spawn_particles(P.x, P.y + 1.2f, P.z, COL_YELLOW, 12);
                    /* Deflect back */
                    spawn_proj(1, -2, P.x, P.y + 1.3f, P.z, B.x - P.x, 0.2f, B.z - P.z, 26.0f, 0.5f, COL_YELLOW);
                } else {
                    P.hp -= 16.0f;
                    P.hit_flash = 0.25f;
                    hitstop_frames = 2;
                    spawn_particles(P.x, P.y + 1.0f, P.z, COL_RED, 10);
                    if (P.hp <= 0) { P.hp = 0; game_state = 3; }
                }
                projs[i].active = 0;
            }
        }
    }

    /* Particles Update */
    for (i = 0; i < MAX_PART; i++) {
        if (!parts[i].active) continue;
        parts[i].x += parts[i].vx * dt;
        parts[i].y += parts[i].vy * dt;
        parts[i].z += parts[i].vz * dt;
        parts[i].vy -= 9.0f * dt;
        parts[i].life -= dt;
        if (parts[i].life <= 0) parts[i].active = 0;
    }

    prev_btns = pad->Buttons;
}

static void render_scene(void) {
    int i;
    unsigned int fog = ARENA_FOG[current_arena];

    sceGuClearColor(fog);
    sceGuClearDepth(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);

    sceGumMatrixMode(GU_PROJECTION);
    sceGumLoadIdentity();
    sceGumPerspective(60.0f, 16.0f / 9.0f, 0.5f, 80.0f);

    sceGumMatrixMode(GU_VIEW);
    sceGumLoadIdentity();
    ScePspFVector3 eye = {
        P.x + sinf(cam_yaw) * 8.5f,
        P.y + 3.2f + cam_pitch * 4.5f,
        P.z + cosf(cam_yaw) * 8.5f
    };
    ScePspFVector3 target = {
        P.lock_on ? (P.x * 0.45f + B.x * 0.55f) : P.x,
        P.y + 1.4f,
        P.lock_on ? (P.z * 0.45f + B.z * 0.55f) : P.z - 2.0f
    };
    ScePspFVector3 up = { 0, 1, 0 };
    sceGumLookAt(&eye, &target, &up);

    /* Floor */
    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();
    ScePspFVector3 fp = { 0, -0.25f, 0 };
    sceGumTranslate(&fp);
    draw_box(38.0f, 0.5f, 38.0f, ARENA_FLOOR[current_arena]);

    /* 4 Arena Pillars / Boulders */
    for (i = 0; i < 4; i++) {
        float px = (i % 2 == 0) ? -9.5f : 9.5f;
        float pz = (i < 2) ? -8.5f : 8.5f;
        sceGumLoadIdentity();
        ScePspFVector3 pp = { px, 2.5f, pz };
        sceGumTranslate(&pp);
        draw_box(1.8f, 5.0f, 1.8f, current_arena == 1 ? 0xFF335533 : 0xFF666677);
    }

    /* Player Wizard */
    sceGumLoadIdentity();
    ScePspFVector3 pp = { P.x, P.y + 0.9f, P.z };
    sceGumTranslate(&pp);
    unsigned int pcol = P.hit_flash > 0 ? COL_RED : (P.immortal_timer > 0 ? COL_CYAN : (P.protego_timer > 0 ? COL_YELLOW : COL_BLUE));
    draw_box(0.9f, 1.8f, 0.9f, pcol);
    if (P.on_broom) {
        sceGumLoadIdentity();
        ScePspFVector3 bp = { P.x, P.y + 0.2f, P.z };
        sceGumTranslate(&bp);
        draw_box(0.3f, 0.2f, 2.6f, 0xFF225588);
    }

    /* Boss */
    sceGumLoadIdentity();
    ScePspFVector3 bpos = { B.x, B.y + (B.type == 1 ? 1.8f : 1.3f), B.z };
    sceGumTranslate(&bpos);
    unsigned int bcol = B.hit_flash > 0 ? COL_WHITE : (B.freeze_timer > 0 ? COL_CYAN : (B.stun_timer > 0 ? COL_YELLOW : (B.type == 3 ? 0xFF332233 : 0xFF443366)));
    draw_box(B.type == 1 ? 2.4f : 1.4f, B.type == 1 ? 3.6f : 2.6f, B.type == 3 ? 2.8f : 1.4f, bcol);

    /* Boss Color-Coded Shield Ring */
    if (B.shield >= 0) {
        unsigned int scol = (B.shield == 0) ? COL_RED : (B.shield == 1 ? COL_YELLOW : COL_PURPLE);
        sceGumLoadIdentity();
        ScePspFVector3 sp = { B.x, B.y + 2.9f, B.z };
        sceGumTranslate(&sp);
        draw_box(2.2f, 0.3f, 2.2f, scol);
    }

    /* Boss Telegraph Halo */
    if (B.telegraph_timer > 0) {
        sceGumLoadIdentity();
        ScePspFVector3 tp = { B.x, B.y + 3.4f, B.z };
        sceGumTranslate(&tp);
        draw_box(1.1f, 0.4f, 1.1f, B.telegraph_kind ? COL_RED : COL_YELLOW);
    }

    /* Projectiles */
    for (i = 0; i < MAX_PROJ; i++) {
        if (!projs[i].active) continue;
        sceGumLoadIdentity();
        ScePspFVector3 prp = { projs[i].x, projs[i].y, projs[i].z };
        sceGumTranslate(&prp);
        draw_box(projs[i].radius, projs[i].radius, projs[i].radius, projs[i].color);
    }

    /* Particles */
    for (i = 0; i < MAX_PART; i++) {
        if (!parts[i].active) continue;
        sceGumLoadIdentity();
        ScePspFVector3 ptp = { parts[i].x, parts[i].y, parts[i].z };
        sceGumTranslate(&ptp);
        draw_box(0.28f, 0.28f, 0.28f, parts[i].color);
    }

    /* 2D Retro PSP HUD Bars */
    if (game_state == 1) {
        /* Player HP bar */
        draw_rect2d(14, 240, 150, 12, COL_DARK);
        draw_rect2d(16, 242, (P.hp / P.max_hp) * 146.0f, 8, COL_GREEN);

        /* Boss HP bar */
        draw_rect2d(115, 12, 250, 12, COL_DARK);
        draw_rect2d(117, 14, (B.hp / B.max_hp) * 246.0f, 8, COL_RED);

        /* Spell slot color badges (R + Face) */
        for (i = 0; i < 4; i++) {
            unsigned int sc = SPELLS[P.equipped[i]].color;
            draw_rect2d(330 + i * 34, 238, 28, 18, P.spell_cd[i] > 0 ? COL_GRAY : sc);
        }

        /* Lock-on reticle */
        if (P.lock_on) {
            draw_rect2d(238, 118, 4, 4, COL_YELLOW);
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
    sceGuShadeModel(GU_FLAT);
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

        /* Text HUD overlay on current draw buffer */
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
            pspDebugScreenSetXY(15, 3);
            pspDebugScreenPrintf("%s", BOSS_NAMES[current_boss]);
            if (show_item_wheel) {
                pspDebugScreenSetXY(18, 12);
                pspDebugScreenPrintf("[ITEM WHEEL - X to Use]");
                pspDebugScreenSetXY(18, 14);
                pspDebugScreenPrintf("%s Immortality (%d)", item_sel == 0 ? ">" : " ", P.potions_imm);
                pspDebugScreenSetXY(18, 15);
                pspDebugScreenPrintf("%s Boss Immune (%d)", item_sel == 1 ? ">" : " ", P.potions_boss);
                pspDebugScreenSetXY(18, 16);
                pspDebugScreenPrintf("%s Flying Broom (%s)", item_sel == 2 ? ">" : " ", P.on_broom ? "ON" : "OFF");
            } else if (show_spell_menu) {
                pspDebugScreenSetXY(14, 8);
                pspDebugScreenPrintf("[SWAP SPELLS - X Equip, Slot:%d]", swap_slot);
                pspDebugScreenSetXY(14, 10);
                pspDebugScreenPrintf("Pick: %s (U/D)", SPELLS[swap_cursor].name);
                pspDebugScreenSetXY(14, 12);
                pspDebugScreenPrintf("Tri:%s Sq:%s O:%s", SPELLS[P.equipped[0]].name, SPELLS[P.equipped[1]].name, SPELLS[P.equipped[2]].name);
            } else {
                pspDebugScreenSetXY(2, 28);
                pspDebugScreenPrintf("Heal:%d  R+T/S/O/X  D-R:Swap", P.potions_heal);
                if (P.spell_lock_timer > 0) {
                    pspDebugScreenSetXY(22, 6);
                    pspDebugScreenPrintf("SPELLS LOCKED!");
                }
            }
        } else if (game_state == 2) {
            pspDebugScreenSetXY(22, 13);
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
