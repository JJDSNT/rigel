#ifndef RIGEL_AGNUS_COPPER_SERVICE_H
#define RIGEL_AGNUS_COPPER_SERVICE_H

#include "rigel/rigel_types.h"

/* A copper cycle with a word to read: the copper has the bus. */
void rigel_copper_service_step_program(RigelContext *ctx);
/* A copper cycle that is free and that the copper does not use: a WAIT compares, a
 * pause after a WAIT, a SKIP or a jump goes by. */
void rigel_copper_service_idle_step(RigelContext *ctx);

#endif
