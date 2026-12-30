/* What a snapshot has of a core: docs/snapshot.md */
#ifndef XTENSA_STATE_H
#define XTENSA_STATE_H

#include "athrill_state.h"
#include "target_cpu.h"

void xtensa_core_state(TargetCoreType *core, const AthrillStateIo *io);
/* All values are there. lines: the levels of the interrupt lines, which have no edge now. */
void xtensa_core_loaded(TargetCoreType *core, uint32 lines);

#endif
