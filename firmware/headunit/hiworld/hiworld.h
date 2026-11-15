#ifndef HIWORLD_H
#define HIWORLD_H

#include "headunit.h"

extern const headunit_protocol_t hiworld_protocol;

/* Identification string reported in command 0xF0. Overridable at build time. */
#ifndef HIWORLD_VERSION_STRING
#define HIWORLD_VERSION_STRING "H1H2OP013A-OSS-0.1"
#endif

#endif /* HIWORLD_H */
