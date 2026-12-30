/*
 * MAC16: 16 by 16 bits into an accumulator of 40 bits.
 */
#include "xtensa_execute.h"

#define SIGN_OF_40 0x8000000000ULL
#define BITS_OF_40 0xffffffffffULL

static sint64 accumulator(const TargetCoreType *core)
{
	uint64 bits = (((uint64)core->reg.acc_high & 0xffU) << 32) | core->reg.acc_low;

	return (sint64)(bits ^ SIGN_OF_40) - (sint64)SIGN_OF_40;
}

static void set_accumulator(TargetCoreType *core, sint64 value)
{
	uint64 bits = (uint64)value & BITS_OF_40;

	core->reg.acc_low = (uint32)bits;
	core->reg.acc_high = (uint32)(bits >> 32);
}

#define MR(place) (core->reg.mr[VALUE(place)])

/* The two halves an instruction names: the first letter is for the first operand. */
#define L(value) ((sint64)(sint16)(value))
#define H(value) ((sint64)(sint16)((value) >> 16))
#define UL(value) ((sint64)((value) & 0xffffU))
#define UH(value) ((sint64)((value) >> 16))

#define MAC16(id, value) \
XTENSA_EXECUTE(id) \
{ \
	set_accumulator(core, (value)); \
	return STD_E_OK; \
}
#define MAC16_HALVES(id, before, first, second) \
MAC16(id##_LL, before (L(first) * L(second))) \
MAC16(id##_HL, before (H(first) * L(second))) \
MAC16(id##_LH, before (L(first) * H(second))) \
MAC16(id##_HH, before (H(first) * H(second)))

MAC16(UMUL_AA_LL, UL(AR(0)) * UL(AR(1)))
MAC16(UMUL_AA_HL, UH(AR(0)) * UL(AR(1)))
MAC16(UMUL_AA_LH, UL(AR(0)) * UH(AR(1)))
MAC16(UMUL_AA_HH, UH(AR(0)) * UH(AR(1)))
MAC16_HALVES(MUL_AA, , AR(0), AR(1))
MAC16_HALVES(MUL_AD, , AR(0), MR(1))
MAC16_HALVES(MUL_DA, , MR(0), AR(1))
MAC16_HALVES(MUL_DD, , MR(0), MR(1))
MAC16_HALVES(MULA_AA, accumulator(core) +, AR(0), AR(1))
MAC16_HALVES(MULA_AD, accumulator(core) +, AR(0), MR(1))
MAC16_HALVES(MULA_DA, accumulator(core) +, MR(0), AR(1))
MAC16_HALVES(MULA_DD, accumulator(core) +, MR(0), MR(1))
MAC16_HALVES(MULS_AA, accumulator(core) -, AR(0), AR(1))
MAC16_HALVES(MULS_AD, accumulator(core) -, AR(0), MR(1))
MAC16_HALVES(MULS_DA, accumulator(core) -, MR(0), AR(1))
MAC16_HALVES(MULS_DD, accumulator(core) -, MR(0), MR(1))

/* ldinc mw, as: the address register moves first, and has the address then. */
static Std_ReturnType load_and_move(TargetCoreType *core, const XtensaInstruction *instruction, uint32 distance)
{
	uint32 address = AR(1) + distance;
	uint32 value;
	Std_ReturnType err = xtensa_load(core, address, 4U, &value);

	if (err == STD_E_OK) {
		MR(0) = value;
		AR(1) = address;
	}
	return err;
}

XTENSA_EXECUTE(LDINC)
{
	return load_and_move(core, instruction, 4U);
}

XTENSA_EXECUTE(LDDEC)
{
	return load_and_move(core, instruction, 0U - 4U);
}

/* mula.da.ll.ldinc mw, as, mx, at: the product has the registers from before the load. */
#define MAC16_LOAD(id, distance, product) \
XTENSA_EXECUTE(id) \
{ \
	sint64 sum = accumulator(core) + (product); \
	Std_ReturnType err = load_and_move(core, instruction, (distance)); \
	if (err == STD_E_OK) { \
		set_accumulator(core, sum); \
	} \
	return err; \
}
#define MAC16_HALVES_LOAD(id, second) \
MAC16_LOAD(id##_LL_LDDEC, 0U - 4U, L(MR(2)) * L(second)) \
MAC16_LOAD(id##_HL_LDDEC, 0U - 4U, H(MR(2)) * L(second)) \
MAC16_LOAD(id##_LH_LDDEC, 0U - 4U, L(MR(2)) * H(second)) \
MAC16_LOAD(id##_HH_LDDEC, 0U - 4U, H(MR(2)) * H(second)) \
MAC16_LOAD(id##_LL_LDINC, 4U, L(MR(2)) * L(second)) \
MAC16_LOAD(id##_HL_LDINC, 4U, H(MR(2)) * L(second)) \
MAC16_LOAD(id##_LH_LDINC, 4U, L(MR(2)) * H(second)) \
MAC16_LOAD(id##_HH_LDINC, 4U, H(MR(2)) * H(second))

MAC16_HALVES_LOAD(MULA_DA, AR(3))
MAC16_HALVES_LOAD(MULA_DD, MR(3))
