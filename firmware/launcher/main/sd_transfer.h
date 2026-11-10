#pragma once
bool sdTransferInit();
// Feed one command line. Responses start with "FILE ".
void sdTransferCommand(char *line);
bool sdTransferBusy();
