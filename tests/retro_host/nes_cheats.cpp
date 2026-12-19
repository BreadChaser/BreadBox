/* Test-only PRG observation: compile the real callback unit with this helper.
 * No test hook is compiled into the shipping core. */
#include "../../systems/nes/core/libretro/libretro.cpp"
static retro_environment_t test_environment;
static bool skip_video(unsigned command,void *data) {
 if(command==RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE){*(int *)data=2;return true;}
 return test_environment(command,data);
}
extern "C" bool bb_test_nes_cheats(void)
{
 if(!emu)return false;
 Nes_Mapper& mapper=*emu->mapper();
 bool lazy=!mapper.has_game_genie();
 uint8_t battery=emu->high_mem()[32];
 retro_cheat_set(19,true,"6020:FF");bb_apply_ram_cheats();
 bool battery_safe=emu->high_mem()[32]==battery;
 retro_cheat_reset();
 if(!lazy || !battery_safe){fprintf(stderr,"NES lazy PRG=%d battery-safe=%d\n",lazy,battery_safe);return false;}
 game_genie_patch_t patch;
 if(patch.decode("APZLGI") || patch.addr!=0xB524 || patch.change_to!=0x10 || patch.compare_with!=-1)return false;
 game_genie_patch_t compared;
 if(compared.decode("GZUXNGEI") || compared.addr!=0xAC3F || compared.change_to!=0x24 ||
    compared.compare_with!=0xD0)return false;
 if(!compared.decode("SZAAAPPP"))return false;
 unsigned offset=patch.addr%emu->cart()->prg_size();
 uint8_t original=emu->cart()->prg()[offset];
 if(original==patch.change_to)return false;
 retro_cheat_set(0,true,"APZLGI");
 if(!mapper.has_game_genie() || emu->cart()->prg()[offset]!=original)return false;
 retro_cheat_set(1,true,"0010:63+0011:42");bb_apply_ram_cheats();
 if(emu->low_mem()[16]!=99 || emu->low_mem()[17]!=66)return false;
 test_environment=environ_cb;environ_cb=skip_video;emu->low_mem()[16]=0;retro_run();environ_cb=test_environment;
 if(emu->low_mem()[16]!=99)return false;
 retro_cheat_set(0,false,"APZLGI");
 if(mapper.has_game_genie() || emu->cart()->prg()[offset]!=original)return false;
 retro_cheat_set(0,true,"APZLGI");retro_cheat_reset();
 if(mapper.has_game_genie() || emu->cart()->prg()[offset]!=original)return false;
 emu->low_mem()[16]=1;bb_apply_ram_cheats();if(emu->low_mem()[16]!=1)return false;
 return true;
}
