#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Call once after PSRAM initialization, before HUB75 and the Doom engine.
int D_ReserveExternalTables(void);

#ifdef __cplusplus
}
#endif
