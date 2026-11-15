#include "test.h"

int tests_run;

int main(void)
{
    run_can_timing_tests();
    run_hiworld_frame_tests();
    run_candump_tests();
    run_astra_h_tests();
    run_integration_tests();
    run_display_tests();
    printf("All %d tests passed.\n", tests_run);
    return 0;
}
