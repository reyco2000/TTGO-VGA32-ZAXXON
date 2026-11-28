/*
 * z80.c - small, portable Zilog Z80 interpreter.  See z80.h.
 *
 * The decoder follows the classic "x/y/z/p/q" opcode decomposition
 * (http://www.z80.info/decoding.htm), which keeps the code short.
 */
#include "z80.h"

#define FC 0x01
#define FN 0x02
#define FP 0x04
#define FX 0x08
#define FH 0x10
#define FY 0x20
#define FZ 0x40
#define FS 0x80

static uint8_t sz53p[256];   /* S, Z, bits 5/3 and parity of a byte */
static uint8_t sz53[256];
static int tables_ready;

static void init_tables(void)
{
    for (int i = 0; i < 256; i++) {
        int p = 0;
        for (int b = 0; b < 8; b++) p ^= (i >> b) & 1;
        sz53[i] = (uint8_t)((i & (FS | FY | FX)) | (i == 0 ? FZ : 0));
        sz53p[i] = (uint8_t)(sz53[i] | (p ? 0 : FP));
    }
    tables_ready = 1;
}

/* ---------------------------------------------------------------- bus */
#define RD(a)     cpu->read(cpu->ctx, (uint16_t)(a))
#define WR(a, v)  cpu->write(cpu->ctx, (uint16_t)(a), (uint8_t)(v))

static inline uint8_t fetch(z80 *cpu) { return RD(cpu->pc++); }
static inline uint16_t fetch16(z80 *cpu)
{
    uint16_t v = RD(cpu->pc);
    v |= (uint16_t)RD((uint16_t)(cpu->pc + 1)) << 8;
    cpu->pc += 2;
    return v;
}
static inline uint16_t rd16(z80 *cpu, uint16_t a)
{
    return (uint16_t)(RD(a) | (RD((uint16_t)(a + 1)) << 8));
}
static inline void wr16(z80 *cpu, uint16_t a, uint16_t v)
{
    WR(a, v & 0xff);
    WR((uint16_t)(a + 1), v >> 8);
}
static inline void push(z80 *cpu, uint16_t v)
{
    cpu->sp -= 2;
    wr16(cpu, cpu->sp, v);
}
static inline uint16_t pop(z80 *cpu)
{
    uint16_t v = rd16(cpu, cpu->sp);
    cpu->sp += 2;
    return v;
}
static inline void inc_r(z80 *cpu) { cpu->r = (uint8_t)((cpu->r & 0x80) | ((cpu->r + 1) & 0x7f)); }

#define BC ((uint16_t)(cpu->b << 8 | cpu->c))
#define DE ((uint16_t)(cpu->d << 8 | cpu->e))
#define HL ((uint16_t)(cpu->h << 8 | cpu->l))
#define SET_BC(v) do { uint16_t t_ = (v); cpu->b = t_ >> 8; cpu->c = t_ & 0xff; } while (0)
#define SET_DE(v) do { uint16_t t_ = (v); cpu->d = t_ >> 8; cpu->e = t_ & 0xff; } while (0)
#define SET_HL(v) do { uint16_t t_ = (v); cpu->h = t_ >> 8; cpu->l = t_ & 0xff; } while (0)

/* ------------------------------------------------------------- ALU */
static inline void add8(z80 *cpu, uint8_t v, int carry)
{
    int c = carry ? (cpu->f & FC) : 0;
    int r = cpu->a + v + c;
    uint8_t res = (uint8_t)r;
    cpu->f = (uint8_t)(sz53[res] | ((r >> 8) & FC) | ((cpu->a ^ v ^ res) & FH) |
                       ((((cpu->a ^ ~v) & (cpu->a ^ res)) & 0x80) ? FP : 0));
    cpu->a = res;
}
static inline void sub8(z80 *cpu, uint8_t v, int carry, int store)
{
    int c = carry ? (cpu->f & FC) : 0;
    int r = cpu->a - v - c;
    uint8_t res = (uint8_t)r;
    uint8_t f = (uint8_t)((sz53[res] & ~(FX | FY)) | FN | ((r >> 8) & FC) |
                          ((cpu->a ^ v ^ res) & FH) |
                          ((((cpu->a ^ v) & (cpu->a ^ res)) & 0x80) ? FP : 0));
    /* CP takes bits 3/5 from the operand, SUB/SBC from the result */
    f |= (store ? res : v) & (FX | FY);
    cpu->f = f;
    if (store) cpu->a = res;
}
static inline void and8(z80 *cpu, uint8_t v) { cpu->a &= v; cpu->f = sz53p[cpu->a] | FH; }
static inline void xor8(z80 *cpu, uint8_t v) { cpu->a ^= v; cpu->f = sz53p[cpu->a]; }
static inline void or8(z80 *cpu, uint8_t v)  { cpu->a |= v; cpu->f = sz53p[cpu->a]; }

ZX_HOT static void alu(z80 *cpu, int op, uint8_t v)
{
    switch (op) {
    case 0: add8(cpu, v, 0); break;
    case 1: add8(cpu, v, 1); break;
    case 2: sub8(cpu, v, 0, 1); break;
    case 3: sub8(cpu, v, 1, 1); break;
    case 4: and8(cpu, v); break;
    case 5: xor8(cpu, v); break;
    case 6: or8(cpu, v); break;
    default: sub8(cpu, v, 0, 0); break;
    }
}

static inline uint8_t inc8(z80 *cpu, uint8_t v)
{
    uint8_t r = (uint8_t)(v + 1);
    cpu->f = (uint8_t)((cpu->f & FC) | sz53[r] | ((v & 0x0f) == 0x0f ? FH : 0) | (v == 0x7f ? FP : 0));
    return r;
}
static inline uint8_t dec8(z80 *cpu, uint8_t v)
{
    uint8_t r = (uint8_t)(v - 1);
    cpu->f = (uint8_t)((cpu->f & FC) | sz53[r] | FN | ((v & 0x0f) == 0 ? FH : 0) | (v == 0x80 ? FP : 0));
    return r;
}
static inline uint16_t add16(z80 *cpu, uint16_t a, uint16_t b)
{
    uint32_t r = (uint32_t)a + b;
    cpu->f = (uint8_t)((cpu->f & (FS | FZ | FP)) | ((r >> 16) & FC) |
                       (((a ^ b ^ r) >> 8) & FH) | ((r >> 8) & (FX | FY)));
    return (uint16_t)r;
}
static inline uint16_t adc16(z80 *cpu, uint16_t a, uint16_t b)
{
    uint32_t r = (uint32_t)a + b + (cpu->f & FC);
    uint16_t res = (uint16_t)r;
    cpu->f = (uint8_t)(((res >> 8) & (FS | FX | FY)) | (res == 0 ? FZ : 0) | ((r >> 16) & FC) |
                       (((a ^ b ^ r) >> 8) & FH) |
                       ((((a ^ ~b) & (a ^ res)) & 0x8000) ? FP : 0));
    return res;
}
static inline uint16_t sbc16(z80 *cpu, uint16_t a, uint16_t b)
{
    uint32_t r = (uint32_t)a - b - (cpu->f & FC);
    uint16_t res = (uint16_t)r;
    cpu->f = (uint8_t)(((res >> 8) & (FS | FX | FY)) | (res == 0 ? FZ : 0) | ((r >> 16) & FC) |
                       (((a ^ b ^ r) >> 8) & FH) | FN |
                       ((((a ^ b) & (a ^ res)) & 0x8000) ? FP : 0));
    return res;
}

ZX_HOT static uint8_t rot(z80 *cpu, int op, uint8_t v)
{
    uint8_t r, c;
    switch (op) {
    case 0: c = v >> 7; r = (uint8_t)((v << 1) | c); break;                 /* RLC */
    case 1: c = v & 1;  r = (uint8_t)((v >> 1) | (c << 7)); break;          /* RRC */
    case 2: c = v >> 7; r = (uint8_t)((v << 1) | (cpu->f & FC)); break;     /* RL  */
    case 3: c = v & 1;  r = (uint8_t)((v >> 1) | ((cpu->f & FC) << 7)); break; /* RR */
    case 4: c = v >> 7; r = (uint8_t)(v << 1); break;                       /* SLA */
    case 5: c = v & 1;  r = (uint8_t)((v >> 1) | (v & 0x80)); break;        /* SRA */
    case 6: c = v >> 7; r = (uint8_t)((v << 1) | 1); break;                 /* SLL (undoc) */
    default: c = v & 1; r = v >> 1; break;                                  /* SRL */
    }
    cpu->f = sz53p[r] | c;
    return r;
}

ZX_HOT static void daa(z80 *cpu)
{
    uint8_t a = cpu->a, diff = 0, c = cpu->f & FC, h;
    if ((cpu->f & FH) || (a & 0x0f) > 9) diff = 0x06;
    if (c || a > 0x99) { diff |= 0x60; c = FC; }
    if (cpu->f & FN) {
        h = ((cpu->f & FH) && (a & 0x0f) < 6) ? FH : 0;
        a = (uint8_t)(a - diff);
    } else {
        h = ((a & 0x0f) > 9) ? FH : 0;
        a = (uint8_t)(a + diff);
    }
    cpu->f = (uint8_t)(sz53p[a] | (cpu->f & FN) | c | h);
    cpu->a = a;
}

static inline int cond(z80 *cpu, int cc)
{
    switch (cc) {
    case 0: return !(cpu->f & FZ);
    case 1: return cpu->f & FZ;
    case 2: return !(cpu->f & FC);
    case 3: return cpu->f & FC;
    case 4: return !(cpu->f & FP);
    case 5: return cpu->f & FP;
    case 6: return !(cpu->f & FS);
    default: return cpu->f & FS;
    }
}

/* ------------------------------------------------- register access */
/* idx: 0 = HL, 1 = IX, 2 = IY.  'mem' = address for operand 6. */
typedef struct { int idx; uint16_t mem; int use_mem; } ctx_t;

static inline uint16_t get_hl(z80 *cpu, int idx)
{
    return idx == 0 ? HL : idx == 1 ? cpu->ix : cpu->iy;
}
static inline void set_hl(z80 *cpu, int idx, uint16_t v)
{
    if (idx == 0) SET_HL(v); else if (idx == 1) cpu->ix = v; else cpu->iy = v;
}

ZX_HOT static uint8_t get_r(z80 *cpu, const ctx_t *x, int r)
{
    switch (r) {
    case 0: return cpu->b;
    case 1: return cpu->c;
    case 2: return cpu->d;
    case 3: return cpu->e;
    case 4: if (x->idx && !x->use_mem) return (uint8_t)(get_hl(cpu, x->idx) >> 8); return cpu->h;
    case 5: if (x->idx && !x->use_mem) return (uint8_t)get_hl(cpu, x->idx); return cpu->l;
    case 6: return RD(x->mem);
    default: return cpu->a;
    }
}
ZX_HOT static void set_r(z80 *cpu, const ctx_t *x, int r, uint8_t v)
{
    switch (r) {
    case 0: cpu->b = v; break;
    case 1: cpu->c = v; break;
    case 2: cpu->d = v; break;
    case 3: cpu->e = v; break;
    case 4:
        if (x->idx && !x->use_mem) set_hl(cpu, x->idx, (uint16_t)((get_hl(cpu, x->idx) & 0x00ff) | (v << 8)));
        else cpu->h = v;
        break;
    case 5:
        if (x->idx && !x->use_mem) set_hl(cpu, x->idx, (uint16_t)((get_hl(cpu, x->idx) & 0xff00) | v));
        else cpu->l = v;
        break;
    case 6: WR(x->mem, v); break;
    default: cpu->a = v; break;
    }
}
ZX_HOT static uint16_t get_rp(z80 *cpu, int idx, int p)
{
    switch (p) {
    case 0: return BC;
    case 1: return DE;
    case 2: return get_hl(cpu, idx);
    default: return cpu->sp;
    }
}
ZX_HOT static void set_rp(z80 *cpu, int idx, int p, uint16_t v)
{
    switch (p) {
    case 0: SET_BC(v); break;
    case 1: SET_DE(v); break;
    case 2: set_hl(cpu, idx, v); break;
    default: cpu->sp = v; break;
    }
}
ZX_HOT static uint16_t get_rp2(z80 *cpu, int idx, int p)
{
    if (p == 3) return (uint16_t)(cpu->a << 8 | cpu->f);
    return get_rp(cpu, idx, p);
}
ZX_HOT static void set_rp2(z80 *cpu, int idx, int p, uint16_t v)
{
    if (p == 3) { cpu->a = v >> 8; cpu->f = v & 0xff; }
    else set_rp(cpu, idx, p, v);
}

/* ---------------------------------------------------------- CB / DDCB */
ZX_HOT static int exec_cb(z80 *cpu, int idx, uint16_t addr)
{
    uint8_t op = idx ? RD(cpu->pc++) : fetch(cpu);
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7;
    ctx_t c = { 0, idx ? addr : HL, 1 };
    int reg = idx ? 6 : z;
    uint8_t v;
    if (!idx) inc_r(cpu);
    v = get_r(cpu, &c, reg);
    switch (x) {
    case 0:
        v = rot(cpu, y, v);
        set_r(cpu, &c, reg, v);
        if (idx && z != 6) set_r(cpu, &c, z, v);   /* undocumented copy */
        break;
    case 1: {
        uint8_t r = v & (1 << y);
        cpu->f = (uint8_t)((cpu->f & FC) | FH | (sz53p[r] & ~(FX | FY)) | (v & (FX | FY)));
        if (reg == 6) cpu->f = (uint8_t)((cpu->f & ~(FX | FY)) | ((c.mem >> 8) & (FX | FY)));
        return idx ? 20 : (reg == 6 ? 12 : 8);
    }
    case 2:
        v &= (uint8_t)~(1 << y);
        set_r(cpu, &c, reg, v);
        if (idx && z != 6) set_r(cpu, &c, z, v);
        break;
    default:
        v |= (uint8_t)(1 << y);
        set_r(cpu, &c, reg, v);
        if (idx && z != 6) set_r(cpu, &c, z, v);
        break;
    }
    return idx ? 23 : (reg == 6 ? 15 : 8);
}

/* --------------------------------------------------------------- ED */
ZX_HOT static int exec_ed(z80 *cpu)
{
    uint8_t op = fetch(cpu);
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7, p = y >> 1, q = y & 1;
    ctx_t c = { 0, HL, 1 };
    inc_r(cpu);
    if (x == 1) {
        switch (z) {
        case 0: {
            uint8_t v = cpu->in ? cpu->in(cpu->ctx, BC) : 0xff;
            if (y != 6) set_r(cpu, &c, y, v);
            cpu->f = (uint8_t)((cpu->f & FC) | sz53p[v]);
            return 12;
        }
        case 1:
            if (cpu->out) cpu->out(cpu->ctx, BC, y == 6 ? 0 : get_r(cpu, &c, y));
            return 12;
        case 2:
            if (q == 0) SET_HL(sbc16(cpu, HL, get_rp(cpu, 0, p)));
            else        SET_HL(adc16(cpu, HL, get_rp(cpu, 0, p)));
            return 15;
        case 3: {
            uint16_t nn = fetch16(cpu);
            if (q == 0) wr16(cpu, nn, get_rp(cpu, 0, p));
            else set_rp(cpu, 0, p, rd16(cpu, nn));
            return 20;
        }
        case 4: {
            uint8_t a = cpu->a;
            cpu->a = 0;
            sub8(cpu, a, 0, 1);
            return 8;
        }
        case 5:
            cpu->iff1 = cpu->iff2;
            cpu->pc = pop(cpu);
            return 14;
        case 6:
            cpu->im = (uint8_t)((y & 3) == 0 ? 0 : (y & 3) == 1 ? 0 : (y & 3) == 2 ? 1 : 2);
            return 8;
        default:
            switch (y) {
            case 0: cpu->i = cpu->a; return 9;
            case 1: cpu->r = cpu->a; return 9;
            case 2: cpu->a = cpu->i; cpu->f = (uint8_t)((cpu->f & FC) | sz53[cpu->a] | (cpu->iff2 ? FP : 0)); return 9;
            case 3: cpu->a = cpu->r; cpu->f = (uint8_t)((cpu->f & FC) | sz53[cpu->a] | (cpu->iff2 ? FP : 0)); return 9;
            case 4: {      /* RRD */
                uint8_t m = RD(HL);
                WR(HL, (uint8_t)((cpu->a << 4) | (m >> 4)));
                cpu->a = (uint8_t)((cpu->a & 0xf0) | (m & 0x0f));
                cpu->f = (uint8_t)((cpu->f & FC) | sz53p[cpu->a]);
                return 18;
            }
            case 5: {      /* RLD */
                uint8_t m = RD(HL);
                WR(HL, (uint8_t)((m << 4) | (cpu->a & 0x0f)));
                cpu->a = (uint8_t)((cpu->a & 0xf0) | (m >> 4));
                cpu->f = (uint8_t)((cpu->f & FC) | sz53p[cpu->a]);
                return 18;
            }
            default: return 8;
            }
        }
    }
    if (x == 2 && z <= 3 && y >= 4) {
        int dir = (y & 1) ? -1 : 1;     /* LDD/CPD/IND/OUTD */
        int rep = y >= 6;
        switch (z) {
        case 0: {                         /* LDI / LDD / LDIR / LDDR */
            uint8_t v = RD(HL);
            WR(DE, v);
            SET_HL(HL + dir);
            SET_DE(DE + dir);
            SET_BC(BC - 1);
            {
                uint8_t n = (uint8_t)(v + cpu->a);
                cpu->f = (uint8_t)((cpu->f & (FS | FZ | FC)) | (BC ? FP : 0) | (n & FX) | ((n << 4) & FY));
            }
            if (rep && BC) { cpu->pc -= 2; return 21; }
            return 16;
        }
        case 1: {                         /* CPI / CPD / CPIR / CPDR */
            uint8_t v = RD(HL);
            uint8_t r = (uint8_t)(cpu->a - v);
            uint8_t h = (uint8_t)((cpu->a ^ v ^ r) & FH);
            uint8_t n = (uint8_t)(r - (h ? 1 : 0));
            SET_HL(HL + dir);
            SET_BC(BC - 1);
            cpu->f = (uint8_t)((cpu->f & FC) | (sz53[r] & ~(FX | FY)) | h | FN | (BC ? FP : 0) |
                               (n & FX) | ((n << 4) & FY));
            if (rep && BC && r) { cpu->pc -= 2; return 21; }
            return 16;
        }
        case 2: {                         /* INI / IND / INIR / INDR */
            uint8_t v = cpu->in ? cpu->in(cpu->ctx, BC) : 0xff;
            WR(HL, v);
            SET_HL(HL + dir);
            cpu->b--;
            cpu->f = (uint8_t)(sz53[cpu->b] | FN);
            if (rep && cpu->b) { cpu->pc -= 2; return 21; }
            return 16;
        }
        default: {                        /* OUTI / OUTD / OTIR / OTDR */
            uint8_t v = RD(HL);
            cpu->b--;
            if (cpu->out) cpu->out(cpu->ctx, BC, v);
            SET_HL(HL + dir);
            cpu->f = (uint8_t)(sz53[cpu->b] | FN);
            if (rep && cpu->b) { cpu->pc -= 2; return 21; }
            return 16;
        }
        }
    }
    return 8;    /* ED NOP */
}

/* ------------------------------------------------------ main opcodes */
ZX_HOT static int exec_main(z80 *cpu, uint8_t op, int idx)
{
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7, p = y >> 1, q = y & 1;
    int extra = idx ? 4 : 0;
    ctx_t c = { idx, HL, 0 };

    /* does the instruction use the (HL)/(IX+d) operand? */
    if ((x == 0 && (z == 4 || z == 5 || z == 6) && y == 6) ||
        (x == 1 && (y == 6 || z == 6) && !(y == 6 && z == 6)) ||
        (x == 2 && z == 6)) {
        c.use_mem = 1;
        if (idx) {
            int8_t d = (int8_t)fetch(cpu);
            c.mem = (uint16_t)(get_hl(cpu, idx) + d);
            extra += 8;
        } else {
            c.mem = HL;
        }
    }

    switch (x) {
    case 0:
        switch (z) {
        case 0:
            switch (y) {
            case 0: return 4;
            case 1: {
                uint8_t t;
                t = cpu->a; cpu->a = cpu->a_; cpu->a_ = t;
                t = cpu->f; cpu->f = cpu->f_; cpu->f_ = t;
                return 4;
            }
            case 2: {
                int8_t d = (int8_t)fetch(cpu);
                if (--cpu->b) { cpu->pc = (uint16_t)(cpu->pc + d); return 13; }
                return 8;
            }
            case 3: {
                int8_t d = (int8_t)fetch(cpu);
                cpu->pc = (uint16_t)(cpu->pc + d);
                return 12;
            }
            default: {
                int8_t d = (int8_t)fetch(cpu);
                if (cond(cpu, y - 4)) { cpu->pc = (uint16_t)(cpu->pc + d); return 12; }
                return 7;
            }
            }
        case 1:
            if (q == 0) { set_rp(cpu, idx, p, fetch16(cpu)); return 10 + extra; }
            set_hl(cpu, idx, add16(cpu, get_hl(cpu, idx), get_rp(cpu, idx, p)));
            return 11 + extra;
        case 2:
            switch (y) {
            case 0: WR(BC, cpu->a); return 7;
            case 1: cpu->a = RD(BC); return 7;
            case 2: WR(DE, cpu->a); return 7;
            case 3: cpu->a = RD(DE); return 7;
            case 4: wr16(cpu, fetch16(cpu), get_hl(cpu, idx)); return 16 + extra;
            case 5: set_hl(cpu, idx, rd16(cpu, fetch16(cpu))); return 16 + extra;
            case 6: WR(fetch16(cpu), cpu->a); return 13;
            default: cpu->a = RD(fetch16(cpu)); return 13;
            }
        case 3:
            set_rp(cpu, idx, p, (uint16_t)(get_rp(cpu, idx, p) + (q ? -1 : 1)));
            return 6 + extra;
        case 4:
            set_r(cpu, &c, y, inc8(cpu, get_r(cpu, &c, y)));
            return (y == 6 ? 11 : 4) + extra;
        case 5:
            set_r(cpu, &c, y, dec8(cpu, get_r(cpu, &c, y)));
            return (y == 6 ? 11 : 4) + extra;
        case 6:
            set_r(cpu, &c, y, fetch(cpu));
            return (y == 6 ? 10 : 7) + (idx && y == 6 ? 5 : extra);
        default:
            switch (y) {
            case 0: { uint8_t cy = cpu->a >> 7; cpu->a = (uint8_t)((cpu->a << 1) | cy);
                      cpu->f = (uint8_t)((cpu->f & (FS | FZ | FP)) | (cpu->a & (FX | FY)) | cy); return 4; }
            case 1: { uint8_t cy = cpu->a & 1; cpu->a = (uint8_t)((cpu->a >> 1) | (cy << 7));
                      cpu->f = (uint8_t)((cpu->f & (FS | FZ | FP)) | (cpu->a & (FX | FY)) | cy); return 4; }
            case 2: { uint8_t cy = cpu->a >> 7; cpu->a = (uint8_t)((cpu->a << 1) | (cpu->f & FC));
                      cpu->f = (uint8_t)((cpu->f & (FS | FZ | FP)) | (cpu->a & (FX | FY)) | cy); return 4; }
            case 3: { uint8_t cy = cpu->a & 1; cpu->a = (uint8_t)((cpu->a >> 1) | ((cpu->f & FC) << 7));
                      cpu->f = (uint8_t)((cpu->f & (FS | FZ | FP)) | (cpu->a & (FX | FY)) | cy); return 4; }
            case 4: daa(cpu); return 4;
            case 5: cpu->a = (uint8_t)~cpu->a;
                    cpu->f = (uint8_t)((cpu->f & (FS | FZ | FP | FC)) | FH | FN | (cpu->a & (FX | FY))); return 4;
            case 6: cpu->f = (uint8_t)((cpu->f & (FS | FZ | FP)) | FC | (cpu->a & (FX | FY))); return 4;
            default: cpu->f = (uint8_t)(((cpu->f & (FS | FZ | FP | FC)) | ((cpu->f & FC) ? FH : 0) |
                                         (cpu->a & (FX | FY))) ^ FC); return 4;
            }
        }
    case 1:
        if (y == 6 && z == 6) { cpu->halted = 1; cpu->pc--; return 4; }
        set_r(cpu, &c, y, get_r(cpu, &c, z));
        return (c.use_mem ? 7 : 4) + extra;
    case 2:
        alu(cpu, y, get_r(cpu, &c, z));
        return (c.use_mem ? 7 : 4) + extra;
    default:
        switch (z) {
        case 0:
            if (cond(cpu, y)) { cpu->pc = pop(cpu); return 11; }
            return 5;
        case 1:
            if (q == 0) { set_rp2(cpu, idx, p, pop(cpu)); return 10 + extra; }
            switch (p) {
            case 0: cpu->pc = pop(cpu); return 10;
            case 1: {
                uint8_t t;
                t = cpu->b; cpu->b = cpu->b_; cpu->b_ = t;
                t = cpu->c; cpu->c = cpu->c_; cpu->c_ = t;
                t = cpu->d; cpu->d = cpu->d_; cpu->d_ = t;
                t = cpu->e; cpu->e = cpu->e_; cpu->e_ = t;
                t = cpu->h; cpu->h = cpu->h_; cpu->h_ = t;
                t = cpu->l; cpu->l = cpu->l_; cpu->l_ = t;
                return 4;
            }
            case 2: cpu->pc = get_hl(cpu, idx); return 4 + extra;
            default: cpu->sp = get_hl(cpu, idx); return 6 + extra;
            }
        case 2: {
            uint16_t nn = fetch16(cpu);
            if (cond(cpu, y)) cpu->pc = nn;
            return 10;
        }
        case 3:
            switch (y) {
            case 0: cpu->pc = fetch16(cpu); return 10;
            case 1: return exec_cb(cpu, idx, 0) ;
            case 2: {
                uint8_t n = fetch(cpu);
                if (cpu->out) cpu->out(cpu->ctx, (uint16_t)(cpu->a << 8 | n), cpu->a);
                return 11;
            }
            case 3: { uint8_t n = fetch(cpu);
                      cpu->a = cpu->in ? cpu->in(cpu->ctx, (uint16_t)(cpu->a << 8 | n)) : 0xff; return 11; }
            case 4: {
                uint16_t v = rd16(cpu, cpu->sp);
                wr16(cpu, cpu->sp, get_hl(cpu, idx));
                set_hl(cpu, idx, v);
                return 19 + extra;
            }
            case 5: {
                uint8_t t;
                t = cpu->d; cpu->d = cpu->h; cpu->h = t;
                t = cpu->e; cpu->e = cpu->l; cpu->l = t;
                return 4;
            }
            case 6: cpu->iff1 = cpu->iff2 = 0; return 4;
            default: cpu->iff1 = cpu->iff2 = 1; cpu->ei_delay = 1; return 4;
            }
        case 4: {
            uint16_t nn = fetch16(cpu);
            if (cond(cpu, y)) { push(cpu, cpu->pc); cpu->pc = nn; return 17; }
            return 10;
        }
        case 5:
            if (q == 0) { push(cpu, get_rp2(cpu, idx, p)); return 11 + extra; }
            if (p == 0) {
                uint16_t nn = fetch16(cpu);
                push(cpu, cpu->pc);
                cpu->pc = nn;
                return 17;
            }
            /* DD / ED / FD prefixes are handled in z80_step */
            return 4;
        case 6:
            alu(cpu, y, fetch(cpu));
            return 7;
        default:
            push(cpu, cpu->pc);
            cpu->pc = (uint16_t)(y * 8);
            return 11;
        }
    }
}

/* ------------------------------------------------------------ public */
void z80_reset(z80 *cpu)
{
    if (!tables_ready) init_tables();
    cpu->pc = 0;
    cpu->sp = 0xffff;
    cpu->a = cpu->f = 0xff;
    cpu->i = cpu->r = 0;
    cpu->iff1 = cpu->iff2 = 0;
    cpu->im = 0;
    cpu->halted = 0;
    cpu->ei_delay = 0;
    cpu->nmi_pending = 0;
    cpu->irq_vector = 0xff;
}

void z80_nmi(z80 *cpu) { cpu->nmi_pending = 1; }
void z80_set_irq(z80 *cpu, int asserted) { cpu->irq_line = (uint8_t)(asserted != 0); }

ZX_HOT int z80_step(z80 *cpu)
{
    int t;
    if (cpu->nmi_pending) {
        cpu->nmi_pending = 0;
        if (cpu->halted) { cpu->halted = 0; cpu->pc++; }
        cpu->iff2 = cpu->iff1;
        cpu->iff1 = 0;
        inc_r(cpu);
        push(cpu, cpu->pc);
        cpu->pc = 0x0066;
        cpu->cycles += 11;
        return 11;
    }
    if (cpu->irq_line && cpu->iff1 && !cpu->ei_delay) {
        if (cpu->halted) { cpu->halted = 0; cpu->pc++; }
        cpu->iff1 = cpu->iff2 = 0;
        inc_r(cpu);
        push(cpu, cpu->pc);
        if (cpu->im == 2)
            cpu->pc = rd16(cpu, (uint16_t)(cpu->i << 8 | cpu->irq_vector));
        else if (cpu->im == 1 || cpu->irq_vector == 0xff)
            cpu->pc = 0x0038;
        else
            cpu->pc = (uint16_t)(cpu->irq_vector & 0x38);   /* IM0 with an RST opcode */
        t = cpu->im == 2 ? 19 : 13;
        cpu->cycles += (uint64_t)t;
        return t;
    }
    cpu->ei_delay = 0;

    {
        uint8_t op = fetch(cpu);
        inc_r(cpu);
        if (op == 0xdd || op == 0xfd) {
            int idx = op == 0xdd ? 1 : 2;
            op = fetch(cpu);
            inc_r(cpu);
            /* chains of prefixes: the last one wins */
            while (op == 0xdd || op == 0xfd) {
                idx = op == 0xdd ? 1 : 2;
                op = fetch(cpu);
                inc_r(cpu);
                cpu->cycles += 4;
            }
            if (op == 0xcb) {
                int8_t d = (int8_t)fetch(cpu);
                t = exec_cb(cpu, idx, (uint16_t)(get_hl(cpu, idx) + d));
            } else if (op == 0xed) {
                t = exec_ed(cpu) + 4;
            } else {
                t = exec_main(cpu, op, idx);
            }
        } else if (op == 0xcb) {
            t = exec_cb(cpu, 0, 0);
        } else if (op == 0xed) {
            t = exec_ed(cpu);
        } else {
            t = exec_main(cpu, op, 0);
        }
    }
    cpu->cycles += (uint64_t)t;
    return t;
}

ZX_HOT int z80_run(z80 *cpu, int cycles)
{
    int done = 0;
    while (done < cycles)
        done += z80_step(cpu);
    return done;
}
