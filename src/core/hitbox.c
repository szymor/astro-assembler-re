/*
 * Hitboxes and list entries. The box routines read an object (EDI) and leave
 * its box in 16-bit words: CX..DX the x range (less the horizontal scroll at
 * 0x4b1f9a where the object lives in the 400-wide playfield), AX..BX the y
 * range; the upper halves of the registers are kept. Enemy1_TwinPod_Box_q to
 * Enemy9_Turner_Box_q serve the nine enemy classes (each with its own table), in
 * the order the collision routines check them; BossArm_SegmentBox1_q to 5 the
 * five segments of a boss part (the level-2 and level-3 bosses). Each step
 * keeps the flags of the instruction it is, so the last one decides what the
 * caller sees.
 */
#include "core.h"

typedef struct { uint32_t eax, ebx, ecx, edx; } box_regs;

static void box_load(box_regs *r) { r->eax = EAX; r->ebx = EBX; r->ecx = ECX; r->edx = EDX; }
static void box_store(const box_regs *r)
{
    WR_REG(R_EAX, 4, r->eax); WR_REG(R_EBX, 4, r->ebx); WR_REG(R_ECX, 4, r->ecx); WR_REG(R_EDX, 4, r->edx);
}
#define AXV lo16(r.eax)
#define BXV lo16(r.ebx)
#define CXV lo16(r.ecx)
#define DXV lo16(r.edx)
#define SET_AX(v) set_lo16(&r.eax, (v))
#define SET_BX(v) set_lo16(&r.ebx, (v))
#define SET_CX(v) set_lo16(&r.ecx, (v))
#define SET_DX(v) set_lo16(&r.edx, (v))
#define F16(off) rd16(EDI + (off))
#define SCROLL rd16(G_SCROLL_X)

/* SAR r16, n for n >= 2: CF = the last bit out, SF, ZF, PF; OF unchanged. */
static uint16_t sar16(uint16_t a, unsigned n)
{
    set_flag(R_CF, (((int16_t)a >> (n - 1)) & 1) != 0);
    const uint16_t v = (uint16_t)((int16_t)a >> n);
    flags_szp16(v);
    return v;
}

#define BOX_FN(addr) HAND_FN(addr) { box_regs r; box_load(&r);
#define BOX_END box_store(&r); x86_ret(); }

BOX_FN(4342e0)
    SET_CX(GET(enemy1_record, EDI, x)); SET_AX(GET(enemy1_record, EDI, y));
    SET_CX(sar16(CXV, 5));
    SET_AX(add16(AXV, GET(enemy1_record, EDI, kind.box_y)));
    SET_CX(sub16(CXV, SCROLL));
    SET_CX(add16(CXV, GET(enemy1_record, EDI, kind.box_x)));
    SET_BX(AXV); SET_BX(add16(BXV, GET(enemy1_record, EDI, kind.box_h)));
    SET_DX(CXV); SET_DX(add16(DXV, GET(enemy1_record, EDI, kind.box_w)));
BOX_END

BOX_FN(43430a)
    SET_CX(GET(enemy2_record, EDI, x)); SET_AX(GET(enemy2_record, EDI, y));
    SET_CX(add16(CXV, CXV)); SET_AX(add16(AXV, AXV));
    SET_CX(sub16(CXV, GET(enemy2_record, EDI, kind.box_x))); SET_AX(sub16(AXV, GET(enemy2_record, EDI, kind.box_y)));
    SET_DX(CXV); SET_BX(AXV);
    SET_DX(add16(DXV, GET(enemy2_record, EDI, kind.box_w))); SET_BX(add16(BXV, GET(enemy2_record, EDI, kind.box_h)));
BOX_END

BOX_FN(434338)
    SET_CX(GET(enemy3_record, EDI, x)); SET_AX(GET(enemy3_record, EDI, y));
    SET_CX(sub16(CXV, SCROLL)); SET_CX(sub16(CXV, GET(enemy3_record, EDI, kind.box_x))); SET_AX(sub16(AXV, GET(enemy3_record, EDI, kind.box_y)));
    SET_DX(CXV); SET_BX(AXV);
    SET_DX(add16(DXV, GET(enemy3_record, EDI, kind.box_w))); SET_BX(add16(BXV, GET(enemy3_record, EDI, kind.box_h)));
BOX_END

BOX_FN(43435e)
    SET_CX(GET(enemy4_record, EDI, x)); SET_AX(GET(enemy4_record, EDI, y));
    SET_CX(sar16(CXV, 5)); SET_AX(add16(AXV, AXV));
    SET_CX(sub16(CXV, SCROLL));
    SET_AX(add16(AXV, GET(enemy4_record, EDI, kind.box_y))); SET_CX(add16(CXV, GET(enemy4_record, EDI, kind.box_x)));
    SET_BX(AXV); SET_DX(CXV);
    SET_BX(add16(BXV, GET(enemy4_record, EDI, kind.box_h))); SET_DX(add16(DXV, GET(enemy4_record, EDI, kind.box_w)));
BOX_END

BOX_FN(43438b)
    SET_CX(GET(enemy5_record, EDI, x));
    SET_CX(add16(CXV, GET(enemy5_record, EDI, kind.box_x))); SET_CX(sub16(CXV, SCROLL));
    SET_DX(CXV); SET_DX(add16(DXV, GET(enemy5_record, EDI, kind.box_w)));
    SET_AX(GET(enemy5_record, EDI, y)); SET_AX(add16(AXV, GET(enemy5_record, EDI, kind.box_y)));
    SET_BX(AXV); SET_BX(add16(BXV, GET(enemy5_record, EDI, kind.box_h)));
BOX_END

BOX_FN(4343d4)
    SET_CX(GET(enemy6_record, EDI, x)); SET_AX(GET(enemy6_record, EDI, y));
    SET_CX(add16(CXV, CXV)); SET_AX(add16(AXV, AXV));
    SET_CX(add16(CXV, GET(enemy6_record, EDI, box_x))); SET_AX(add16(AXV, GET(enemy6_record, EDI, box_y)));
    SET_DX(CXV); SET_BX(AXV);
    SET_DX(add16(DXV, GET(enemy6_record, EDI, box_w))); SET_BX(add16(BXV, GET(enemy6_record, EDI, box_h)));
BOX_END

BOX_FN(4343f9)
    SET_CX(GET(enemy7_record, EDI, x)); SET_AX(GET(enemy7_record, EDI, y));
    SET_CX(add16(CXV, CXV)); SET_AX(add16(AXV, AXV));
    SET_CX(sub16(CXV, SCROLL));
    SET_CX(add16(CXV, GET(enemy7_record, EDI, offset_x))); SET_CX(add16(CXV, GET(enemy7_record, EDI, box_x)));
    SET_AX(add16(AXV, GET(enemy7_record, EDI, box_y)));
    SET_DX(CXV); SET_BX(AXV);
    SET_DX(add16(DXV, GET(enemy7_record, EDI, box_w))); SET_BX(add16(BXV, GET(enemy7_record, EDI, box_h)));
BOX_END

BOX_FN(434429)
    SET_CX(rd16(AT(enemy8_record, EDI, x) + 2)); SET_AX(rd16(AT(enemy8_record, EDI, y) + 2));
    SET_CX(sub16(CXV, SCROLL));
    SET_CX(add16(CXV, GET(enemy8_record, EDI, box_x))); SET_AX(add16(AXV, GET(enemy8_record, EDI, box_y)));
    SET_DX(CXV); SET_BX(AXV);
    SET_DX(add16(DXV, GET(enemy8_record, EDI, box_w))); SET_BX(add16(BXV, GET(enemy8_record, EDI, box_h)));
BOX_END

/* A box around a position kept in 17.15 fixed point at EDI + x, EDI + y,
 * with the half sizes hw, hh. */
#define FIXED_BOX(addr, x, y, hw, hh)                                       \
    BOX_FN(addr)                                                            \
        r.eax = rd32(EDI + (x)); r.ebx = rd32(EDI + (y));                   \
        r.eax = sar32(r.eax, 15); r.ebx = sar32(r.ebx, 15);                 \
        SET_CX(AXV); SET_DX(BXV);                                           \
        SET_AX(sub16(AXV, hw)); SET_BX(sub16(BXV, hh));                     \
        SET_CX(add16(CXV, hw)); SET_DX(add16(DXV, hh));                     \
    BOX_END
FIXED_BOX(43444f, 0xc, 0x10, 0xe, 0xc)
FIXED_BOX(434472, 0x14, 0x18, 0xc, 0xa)
FIXED_BOX(434495, 0x1c, 0x20, 0xc, 0xa)
FIXED_BOX(4344b8, 0x24, 0x28, 0xc, 0xa)
FIXED_BOX(4344db, 0x2c, 0x30, 0x8, 0x7)

BOX_FN(4345a6)                                  /* class 10 */
    SET_CX(GET(enemy10_record, EDI, x)); SET_AX(GET(enemy10_record, EDI, y));
    SET_CX(add16(CXV, GET(enemy10_record, EDI, course_x))); SET_AX(add16(AXV, GET(enemy10_record, EDI, course_y)));
    SET_CX(sub16(CXV, SCROLL));
    SET_CX(add16(CXV, GET(enemy10_record, EDI, box_x))); SET_AX(add16(AXV, GET(enemy10_record, EDI, box_y)));
    SET_DX(CXV); SET_BX(AXV);
    SET_DX(add16(DXV, GET(enemy10_record, EDI, box_w))); SET_BX(add16(BXV, GET(enemy10_record, EDI, box_h)));
BOX_END

BOX_FN(43457c)
    r.ecx = GET(enemy9_record, EDI, x); r.eax = GET(enemy9_record, EDI, y);
    r.ecx = sar32(r.ecx, 15); r.eax = sar32(r.eax, 15);
    SET_CX(sub16(CXV, SCROLL));
    SET_CX(add16(CXV, GET(enemy9_record, EDI, kind.box_x))); SET_AX(add16(AXV, GET(enemy9_record, EDI, kind.box_y)));
    SET_DX(CXV); SET_BX(AXV);
    SET_DX(add16(DXV, GET(enemy9_record, EDI, kind.box_w))); SET_BX(add16(BXV, GET(enemy9_record, EDI, kind.box_h)));
BOX_END

