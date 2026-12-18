/* Keep extended profile values outside the frozen poller. Its mapping table
 * receives only ordinary game IDs or None, even during a Turbo pulse. */
#include "app_input.h"
#include "ps1_progress_paths.h"
#include <stdio.h>
#include "bb_feature_ui.h"
#include "app_main.h"
#include <libretro.h>
#include "control_runtime.h"
#include "cold_code.h"
#include <string.h>
BB_MENU_OBJECT;
#pragma GCC optimize ("Os")
extern int __real_input_map_raw(int),__real_input_map_get(int);
extern void __real_input_map_set(int,int),__real_input_map_reset(void);


static const unsigned binding_keys[]={KEY_A,KEY_B,KEY_X,KEY_Y,KEY_L,KEY_R,KEY_ZL,KEY_ZR,KEY_START,KEY_SELECT};
static struct {
 unsigned char ext[INPUT_PHYSICAL_N];
 unsigned phase,turbo;
 control_commands commands;
} bindings BB_LATE_BSS;
unsigned bb_button_command BB_LATE_BSS;


int __wrap_input_map_raw(int i)
{
 return (unsigned)i<INPUT_PHYSICAL_N && bindings.ext[i]?bindings.ext[i]:__real_input_map_raw(i);
}
int __wrap_input_map_get(int i)
{
 return (unsigned)i<INPUT_PHYSICAL_N && bindings.ext[i]?bindings.ext[i]:__real_input_map_get(i);
}
void __wrap_input_map_reset(void)
{
 memset(&bindings,0,sizeof(bindings));
 __real_input_map_reset();
}
void __wrap_input_map_set(int i,int id)
{
 if((unsigned)i<INPUT_PHYSICAL_N) {
  unsigned bit=binding_keys[i];
  bool extended=cv_state(id) || cv_turbo(id) || id==CV_PAUSE;
  if(id<CV_NONE || (id>INPUT_TURBO_B && !extended))return;
  bindings.commands.pause&=~bit;
  bindings.commands.save&=~bit;
  bindings.commands.load&=~bit;
  bindings.turbo&=~(1u<<i);
  bindings.ext[i]=0;
  if(extended) {
   bindings.ext[i]=id;
   if(id==CV_SAVE)bindings.commands.save|=bit;
   if(id==CV_LOAD)bindings.commands.load|=bit;
   if(id==CV_PAUSE)bindings.commands.pause|=bit;
   if(!cv_turbo(id))id=CV_NONE;
   else if(cv_base(id)==RETRO_DEVICE_ID_JOYPAD_A)id=INPUT_TURBO_A;
   else if(cv_base(id)==RETRO_DEVICE_ID_JOYPAD_B)id=INPUT_TURBO_B;
   else {bindings.turbo|=1u<<i;id=cv_base(id);}
  }
 }
 __real_input_map_set(i,id);
}
void input_buttons_open_hotkeys(const char *key)
{
 /* Keep existing simple-name profiles and NULL system defaults. */
 char tag[sizeof "PS1-00000000"];
 if(key && *key && !bb_profile_identifier(key)){
  snprintf(tag,sizeof tag,PS1_FOLDER_TAG_FMT,(unsigned)ps1_save_name_hash(key));
  key=tag;
 }
 bb_controls_device_open(&bb_active_controls,"ps1",key,true);
 bb_active_controls.speed_ff_row=true;
 bb_active_controls.speed_rewind_row=g_new3ds;
}
void input_buttons_begin(void)
{
 bindings.commands.hold=(control_hold){0};
 bb_button_command=0;
}
/* Filter the snapshot only while the native pad callback is running.
 * Menus, touch and other systems continue reading the transport directly. */
extern void __real_input_transport_handler(void (*)(void));
extern u32 __real_input_keys_held(void);
static void (*native_poll)(void) BB_LATE_BSS;
static bool sampling BB_LATE_BSS, release_only BB_LATE_BSS;
static u32 pad_keys BB_LATE_BSS;
static unsigned command BB_LATE_BSS;

u32 __wrap_input_keys_held(void)
{
 return sampling?pad_keys:__real_input_keys_held();
}

static void sample_pad(void)
{
 control_commands *m=&bindings.commands;
 uint32_t now=(m->save|m->load)?(uint32_t)osGetTime():0;
 command=control_resolve(m,&bb_active_controls,__real_input_keys_held(),input_keys_down(),&pad_keys,now);
 sampling=true;
 native_poll();
 sampling=false;
 if(release_only && !m->blocked)__real_input_transport_handler(native_poll);
}

void __wrap_input_transport_handler(void (*poll)(void))
{
 native_poll=poll;
 if(poll)control_prepare(&bb_active_controls);
 bindings.commands.blocked=__real_input_keys_held();
 bindings.commands.hold=(control_hold){0};
 command=0;
 /* No command masks or shortcuts on a stock PlayStation pad. Register
  * the native callback directly unless a held menu key needs filtering. */
 const int *v=bb_active_controls.profile.value;
 control_commands *m=&bindings.commands;
 release_only=!(m->pause|m->save|m->load|v[BB_CONTROL_PAUSE]|v[BB_CONTROL_SAVE]|v[BB_CONTROL_LOAD]);
 __real_input_transport_handler(poll && (!release_only || m->blocked)?sample_pad:poll);
}

bool input_buttons_poll(void)
{
 if(bb_button_command)return false;
 if(command==1)return true;
 if(command){bb_button_command=command;return false;}
 if(bindings.turbo) {
  bindings.phase=(bindings.phase+1)%6;
  for(unsigned bits=bindings.turbo;bits;bits&=bits-1) {
    int i=__builtin_ctz(bits);
    /* Changing a real binding invalidates the touch layout. Leave it
     * alone between presses and throughout the steady part of a pulse. */
    if(input_keys_held()&binding_keys[i]) {
     int target=bindings.phase>=3?-1:cv_base(bindings.ext[i]);
     if(__real_input_map_raw(i)!=target)__real_input_map_set(i,target);
    }
   }
 }
 return false;
}
