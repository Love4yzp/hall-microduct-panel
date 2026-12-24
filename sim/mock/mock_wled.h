#ifndef MOCK_WLED_H
#define MOCK_WLED_H

/**
 * Simulated LED strip. SIM_WLED_STATE: online (default) | offline (broker down).
 * Commands run through the real wled_protocol code and are printed to stdout.
 */
void mock_wled_start(void);

#endif /* MOCK_WLED_H */
