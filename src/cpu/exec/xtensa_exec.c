#include "xtensa_execute.h"

const XtensaExecutor xtensa_executors[XTENSA_INSTRUCTION_NUM] = {
#define XTENSA_EXECUTOR(id) [XTENSA_##id] = xtensa_execute_##id,
#define XTENSA_SAME_EXECUTOR(id, other) [XTENSA_##id] = xtensa_execute_##other,
#include "xtensa_executors.h"
};
