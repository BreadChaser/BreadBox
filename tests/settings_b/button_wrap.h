/* Match the device's link boundary in the single translation unit host test. */
#undef input_transport_handler
#undef input_keys_held
#define __real_input_transport_handler input_transport_handler
#define __real_input_keys_held input_keys_held
static u64 button_ms;
#define osGetTime() button_ms
#define __real_input_map_raw input_map_raw
#define __real_input_map_get input_map_get
#define __real_input_map_set input_map_set
#define __real_input_map_reset input_map_reset
#include "../../systems/ps1/ps1_button_actions.c"
#undef osGetTime
bb_controls bb_active_controls;
void bb_controls_device_open(bb_controls *c,const char *sys,const char *key,bool shoulders)
{
 uint32_t keys[14]={0};memcpy(keys,binding_keys,sizeof(binding_keys));
 bb_controls_open(c,sys,key,g_new3ds?BB_NEW:BB_OLD,keys,shoulders);
}
#define input_map_raw __wrap_input_map_raw
#define input_map_get __wrap_input_map_get
#define input_map_set __wrap_input_map_set
#define input_map_reset __wrap_input_map_reset
static bool button_menu(void)
{
 if(input_buttons_poll())panel.menu=true;
 return menu_touched();
}
#define menu_touched button_menu
