#ifdef DOOM_PSRAM_TABLES
#include "doom_psram_tables.h"

int P_ReserveExternalInfo(void);
int D_ReserveExternalTics(void);
int R_ReserveExternalAngles(void);

int D_ReserveExternalTables(void)
{
    return P_ReserveExternalInfo() && D_ReserveExternalTics() && R_ReserveExternalAngles();
}
#endif
