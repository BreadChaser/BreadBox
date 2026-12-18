/* The Controls screen is an overlay (its flow is host-tested in tests/control_view): suites that compile the system
 * settings pages without the app's port get a refusal to open it. A strong definition in a suite wins. */
#include "controls_screen.h"
__attribute__((weak)) bool bb_controls_screen_open(bb_controls_diagram_request *request,bool show_game)
{
 (void)request;(void)show_game;
 return false;
}
