/* For the files with the executors: src/cpu/exec/xtensa_executors.h has the list. */
#ifndef XTENSA_EXECUTE_H
#define XTENSA_EXECUTE_H

#include "xtensa_exec.h"

#define XTENSA_EXECUTE(id) Std_ReturnType xtensa_execute_##id(TargetCoreType *core, const XtensaInstruction *instruction)
#define XTENSA_EXECUTOR(id) XTENSA_EXECUTE(id);
#define XTENSA_SAME_EXECUTOR(id, other)
#include "xtensa_executors.h"

/* The operands, counted from 0 in the order of the assembler */
#define VALUE(place) (instruction->operand[place])
#define UNSIGNED_VALUE(place) ((uint32)instruction->operand[place])
#define AR(place) (*xtensa_ar(core, instruction->operand[place]))
#define SIGNED_AR(place) ((sint32)AR(place))

#endif
