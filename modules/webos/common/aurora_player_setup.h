#pragma once

#include <glib-object.h>

#include "ss4s/modapi.h"

/**
 * What LG's player leaves out when NDL builds it. The player hands its decoder and its video sink a
 * "resource-info" structure whose "hfr" and "max-frame-rate" come from the TV's codec table, and that
 * table stops AV1 at 60 fps although the decoder gives out 120. These are changed on their way in.
 * The rate written on each decoded AV1 frame is unknown (0/1), and the TV then takes the video for 60 fps.
 */

/** Frame rate to ask for in the players created from now on, 0 to leave them alone. */
void AuroraPlayerSetupSet(int numerator, int denominator);

/** For each element added to the player, before it gets its resources. The calling module must stay loaded. */
void AuroraPlayerSetupElement(GObject *element, SS4S_LoggingFunction *log);

/** For each GstBuffer between the decoder and the video sink: writes the frame rate if the decoder left it out. */
void AuroraPlayerSetupFrame(void *buffer);
