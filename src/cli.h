#pragma once

// Returns -1 when the process should open the window. Otherwise the process
// exit code for a command that needs no display.
int runCommand(int argc, char **argv);
