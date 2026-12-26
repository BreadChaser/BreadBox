/* PS1 trace positions measured in package 29249. The layout preserves the
 * linked section order except for the named cold entries in core-first.ld.
 * The location counter is relative to the .text output section. */

*pcsx_rearmed_libretro_ctr.a:(
    .text.cdrRead2 .text.cdrWrite2 .text.cdrRead3 .text.cdrWrite3 .text.psxDma3
    .text.cdrDmaInterrupt .text.cdrReset .text.cdrFreeze .text.LidInterrupt .text.lbacache_get
    .text.cdra_do_read .text.lbacache_do .text.cdra_prefetch_thread .text.cdra_stop_thread
    .text.cdra_start_thread .text.cdra_init .text.cdra_shutdown .text.cdra_open .text.cdra_close
    .text.cdra_getTN .text.cdra_getTD .text.cdra_prefetch .text.cdra_readTrack
    .text.cdra_readCDDA .text.cdra_readSub .text.cdra_getBuffer .text.cdra_getStatus
    .text.cdra_set_buf_count .text.cdra_get_buf_count .text.cdra_get_buf_cached_approx
    .text.ClearAllCheats .text.ApplyCheats .text.AddCheat .text.EditCheat
    .text.Apply_Hacks_Cdrom .text.check_unsatisfied_libcrypt .text.xa_decode_data
    .text.xa_decode_sector .text.putquadrgb15 .text.rl2blk .text.mdec_idct_arm
    .text.mdec_rgb24_arm
)
/* The movie decoder keeps the room it had in that package. */
. = 0xcff8;
*pcsx_rearmed_libretro_ctr.a:(
    .text.yuv2rgb15 .text.mdecInit .text.mdecWrite0 .text.mdecRead0 .text.mdecWrite1
    .text.mdecRead1 .text.mdec0Interrupt .text.psxDma1
)
. = 0xd53c;
*pcsx_rearmed_libretro_ctr.a:(
    .text.psxDma0 .text.mdec1Interrupt
    .text.mdecFreeze .text.SetBootRegs .text.getFromCnf .text.PSXGetFileType
    .text.GetCdromFile.part.0 .text.BiosBootBypass .text.LoadCdromMainExe .text.LoadCdromFile
    .text.CheckCdrom .text.fread_to_ram .text.Load .text.CheckResetManualExe .text.SaveState
    .text.LoadState .text.calcCrc .text.MiscShutdown .text.get_build_info .text.GPU__vBlank
    .text.GPU__getScreenInfo .text.SPU__registerScheduleCb .text.SPU__setCDvol
    .text.CDR__getStatus .text.ReleasePlugins .text.LoadPlugins .text.ReloadCdromPlugin
    .text.SetIsoFile .text.GetIsoFile .text.UsingIso .text.SetCdOpenCaseTime .text.AddToPPF
    .text.FreePPFCache .text.CheckPPFCache .text.BuildPPFCache .text.LoadSBI .text.UnloadSBI
    .text.psxBios_abs .text.psxBios_setjmp .text.psxBios_toupper .text.psxBios_tolower
    .text.psxBios_rand .text.psxBios_srand .text.psxBios_free .text.psxBios_InitHeap
    .text.FlushCache .text.psxBios_Exec .text.psxBios_FlushCache .text.psxBios_SendGPU
    .text.psxBios_GPU_cw .text.psxBios_GPU_cwb .text.psxBios_GPU_GetGPUStatus
    .text.psxBios_GetConf .text.psxBios_SetMem .text.psxBios_get_cd_status
    .text.psxBios_StartRCnt .text.psxBios_StopRCnt
)

/* Measured entry: DeliverEvent at 0x111cfc. */
. = 0x11cfc;

*pcsx_rearmed_libretro_ctr.a:(
    .text.DeliverEvent .text.psxBios__bu_init .text.UnDeliverEvent .text.psxBios_DeliverEvent
    .text.get_free_EvCB_slot .text.psxBios_OpenEvent .text.psxBios_TestEvent
    .text.psxBios_DisableEvent .text.psxBios_OpenTh .text.psxBios_CloseTh .text.psxBios_ChangeTh
    .text.psxBios_PAD_dr_ .text.psxBios_PAD_dr .text.psxBios_ResetEntryInt
    .text.psxBios_HookEntryInt .text.psxBios_UnDeliverEvent .text.psxBios_lseek
    .text.psxBios_close .text.psxBios__new_card .text.psxBios__get_error
    .text.psxBios_Krom2RawAdd .text.psxBios_GetC0Table .text.psxBios_GetB0Table
    .text.psxBios__card_chan .text.psxBios_ChangeClearPad .text.psxBios__card_status
    .text.psxBios__card_wait .text.psxBios__card_info .text.psxBios__card_load_dir
    .text.psxBios_SysDeqIntRP_ .text.psxBios_StopPAD .text.psxBios_StopCARD
    .text.psxBios_SysDeqIntRP .text.psxBios_get_free_EvCB_slot .text.psxBios_SysInitMemory
    .text.psxBios_ChangeClearRCnt .text.psxBios_dummy .text.hleExc0_1_2 .text.hleExc1_0_2
    .text.hleExc3_0_2_defint .text.hleExcPadCard2 .text.psxBios_strcat .text.psxBios_strncat
    .text.psxBios_strcpy .text.do_memcpy .text.psxBios_memcpy .text.psxBios_bcopy
    .text.psxBios_sys_a0_4c .text.hleExc0_0_2 .text.psxBios_GPU_SendPackets
    .text.psxBios_SetRCnt .text.psxBios_GetRCnt .text.psxBios_ResetRCnt .text.spu_clear_mem
    .text.card_buf_io .text.psxBios_getc .text.psxBios_putchar_n .text.psxBios__exit
    .text.psxBios_GetSystemInfo .text.psxBios_SystemErrorUnresolvedException .text.psxBios_gets
    .text.psxBios_getchar .text.psxBios_ReturnFromException .text.hleExc0_2_2_syscall
    .text.psxBios_WaitEvent .text.hleC0t .text.hleB0t .text.hleA0t .text.hleDummy
    .text.psxBios_putc .text.hleExcPadCard1 .text.hleBootstrap .text.psxBios_strlen
    .text.psxBios_write_n .text.hleExc1_0_1 .text.psxBios_EnableEvent .text.cdrom_sync.isra.0
    .text.psxBios_labs .text.psxBios_DequeueCdIntr .text.psxBios_putchar .text.hleExc0_0_1
    .text.hleExc0_1_1 .text.psxBios_longjmp .text.psxBios_todigit .text.hleExc1_3_1
    .text.hleExc1_2_1 .text.hleExc1_1_1 .text.psxBios_SysMalloc .text.psxBios_CloseEvent
    .text.do_memset .text.psxBios_bzero .text.psxBios_memset .text.hleExc1_3_2 .text.hleExc1_2_2
    .text.hleExc1_1_2 .text.psxBios_malloc .text.psxBios_calloc .text.psxBios_CdRemove
    .text.qsort_main .text.cdrom_cmd_and_wait .text.psxBios_CdReset_ .text.psxBios_CdReset
    .text.psxBios_realloc .text.write_chain.part.0 .text.psxBiosException .text.psxBios_puts_n
    .text.psxBios_InitRCnt .text.hleExecRet .text.psxBios_qsort .text.psxBios_SysEnqIntRP
    .text.psxBios_InitException .text.psxBios_InitDefInt .text.psxBios_read .text.psxBios_index
    .text.psxBios_strchr .text.psxBios_cd .text.psxBios_StartCARD .text.psxBios_atoi
    .text.psxBios_atol .text.psxBios_format .text.psxBios_EnqueueCdIntr_
    .text.psxBios_EnqueueCdIntr .text.setup_cd_irq_and_events .text.setup_tt
    .text.psxBios_SetConf .text.psxBios_CdInit .text.psxBios_strtok .text.psxBios_StartPAD
    .text.psxBios_rindex .text.psxBios_strrchr .text.budelete .text.psxBios_delete
    .text.psxBios_strspn .text.psxBios_strcspn .text.psxBios_write .text.psxBios_strpbrk
    .text.psxBios__card_read_sector .text.psxBios_strstr .text.psxBios_bcmp .text.psxBios_memcmp
    .text.psxBios_strncpy .text.write_chain .text.psxBios_InitPAD .text.psxBios_PAD_init
    .text.psxBios_InitCARD .text.psxBios__card_write_sector .text.psxBios_GPU_dw
    .text.psxBios_puts .text.psxBios_strcmp .text.psxBios_mem2vram .text.bufile
    .text.psxBios_nextfile .text.psxBios_firstfile .text.psxBios_strncmp .text.do_strtol.part.0
    .text.psxBios_strtol .text.psxBios_strtoul .text.psxBios_Load_ .text.psxBios_Load
    .text.psxBios_LoadExec .text.psxBios_LoadHeader .text.buopen .text.psxBios_open
    .text.psxBios_memmove .text.psxBios_memchr .text.hleB0 .text.hleA0 .text.hleC0
    .text.psxBios_printf_n .text.psxBios_printf .text.psxBios_rename .text.psxBiosSoftcallEnded
    .text.psxBiosSetupBootState .text.psxBiosSetupStdio .text.psxBiosResetTables
    .text.psxBiosInit .text.psxBiosShutdown .text.psxBiosCnfLoaded .text.psxBiosCheckExe
    .text.psxBiosCheckBranch .text.psxBiosFreeze .text.psx3d_patch_clear .text.EmuInit
    .text.EmuReset .text.EmuShutdown .text.EmuUpdate .text._psxRcntWmode .text.psxRcntSet
    .text.psxRcntReset .text.scheduleRcntBase .text.psxGetFps .text.psxRcntUpdate
    .text.psxRcntWcount .text.psxRcntWmode .text.psxRcntWtarget .text.psxRcntRcount0
    .text.psxRcntRcount1 .text.psxRcntRcount2 .text.psxRcntRmode .text.psxRcntRtarget
    .text.psxRcntInit .text.psxRcntFreeze .text.spuInterrupt .text.psxDma4 .text.psxDma2
    .text.gpuInterrupt .text.psxAbortDma2 .text.psxDma6 .text.gpuotcInterrupt .text.psxHwReset
    .text.psxHwWriteIstat .text.psxHwWriteImask .text.psxHwWriteChcr0 .text.psxHwWriteChcr1
    .text.psxHwWriteChcr2 .text.psxHwWriteChcr3 .text.psxHwWriteChcr4 .text.psxHwWriteChcr6
    .text.psxHwWriteDmaPcr32 .text.psxHwWriteDmaIcr32 .text.psxHwWriteGpuSR .text.psxHwReadGpuSR
    .text.psxHwRead8 .text.psxHwRead16 .text.psxHwRead32 .text.psxHwWrite8 .text.psxHwWrite16
    .text.psxHwWrite32 .text.psxHwFreeze .text.intExceptionDebugBp .text.psxBranchNoDelay
    .text.psxDIVU .text.psxMULT .text.psxMULTU .text.psxMTHI .text.psxMTLO .text.psxSPECIAL
    .text.psxCOP1 .text.intReset .text.intClear .text.intShutdown .text.gteSWC2 .text.psxSW
    .text.gteLWC2 .text.psxSB .text.doSWR .text.psxSWR .text.doSWL .text.psxSWL .text.psxSH
    .text.psxDIV .text.psxCOP3 .text.psxMULTU_stall .text.psxMULT_stall .text.gteLWC2_stall
    .text.psxDIVU_stall .text.psxDIV_stall .text.intExecute .text.intExecuteBlock
    .text.gteSWC2_stall .text.intExecuteBp .text.intExecuteBlockBp .text.doBranch .text.psxBGTZ
    .text.psxBLEZ .text.psxBNE .text.psxBEQ .text.psxJAL .text.psxJ .text.psxREGIMM
    .text.psxJALR .text.psxJR .text.psxCOPd .text.psxBREAK .text.psxSYSCALL
    .text.intExceptionInsn .text.intExceptionReservedInsn .text.psxNULL .text.intApplyConfig
    .text.intInit .text.fetchNoCache .text.psxLBU .text.psxLB .text.psxLW .text.psxLHU
    .text.psxLH .text.psxLUI .text.psxMFLO .text.psxMFHI .text.psxSLTIU .text.psxSLTI
    .text.psxADDIU .text.doLWR .text.psxLWR .text.doLWL .text.psxLWL .text.psxXORI .text.psxORI
    .text.psxANDI .text.psxSRA .text.psxSRL .text.psxSLL .text.psxMFLO_stall .text.psxMFHI_stall
    .text.psxSLTU .text.psxSLT .text.psxXOR .text.psxOR .text.psxAND .text.psxSUBU .text.psxADDU
    .text.psxNOR .text.psxSRAV .text.psxSRLV .text.psxSLLV .text.doBranchRegE .text.psxJRe
    .text.psxADDI .text.psxADD .text.psxSUB .text.psxLBe .text.fetchICache .text.psxSWCx
    .text.psxSWRe .text.psxSWLe .text.psxSWe .text.psxSBe .text.psxSHe .text.gteSWC2e_stall
    .text.psxJALRe .text.psxLWCx .text.psxLWRe .text.psxLWLe .text.gteLWC2e_stall .text.psxLWe
    .text.psxLHUe .text.psxLHe .text.psxLBUe .text.psxCOP2 .text.psxCOP2_stall .text.psxHLE
    .text.intFakeFetch .text.MTC0 .text.psxCOP0 .text.execI .text.intNotify .text.psxMapDefault
    .text.psxUnmapDefault .text.mapRam .text.psxMap .text.psxUnmap .text.psxMemReset
    .text.psxMemShutdown .text.psxMemInit .text.psxMemOnIsolate .text.psxMemRead8
    .text.psxMemRead16 .text.psxMemRead32 .text.psxMemWrite8 .text.psxMemWrite16
    .text.psxMemWrite32 .text.irqNoOp .text.schedule_timeslice .text.irq_test .text.gen_interupt
    .text.events_restore .text.psxInit .text.psxShutdown .text.psxException .text.psxBranchTest
    .text.psxBiosJumpTest .text.psxExecuteBiosEnded .text.psxExecuteBios .text.psxReset
    .text.irq10Interrupt .text.psxScheduleIrq10 .text.sioWrite8 .text.sioWriteMode16
    .text.sioWriteCtrl16 .text.sioInterrupt .text.CreateMcd .text.LoadMcd .text.LoadMcds
    .text.ConvertMcd .text.SaveMcd .text.sioRead8 .text.sioReset .text.sioFreeze .text.SPUirq
    .text.spuDelayedIrq .text.SPUschedule .text.spuUpdate .text.gpu_state_change
    .text.PADstartPoll_ .text.PADpoll_ .text.PADpollMain .text.PAD1_startPoll .text.PAD1_poll
    .text.PAD2_startPoll .text.PAD2_poll .text.padReset .text.padFreeze .text.padToggleAnalog
    .text.padAnalogMode .text.padChanged .text.gteMVMVAbugged .text.gteGPL .text.runColor2
    .text.gteNCLIP .text.gteOP_sf1lm1 .text.gteSQR_sf1lm1 .text.gteDCPL_sf1lm1
    .text.gteDPCT_sf1lm1 .text.gteAVSZ3 .text.gteAVSZ4 .text.gteGPF_sf1lm1 .text.gteGPL_sf1lm0
    .text.gteGPL_sf1lm1 .text.gteMVMVAn_sf1lm1 .text.gteMVMVA_mx1v3cv1sf1lm1
    .text.gteMVMVA_mx1v3cv0sf1lm1 .text.gteMVMVA_mx1v2cv1sf1lm1 .text.gteMVMVA_mx1v2cv0sf1lm1
    .text.gteMVMVA_mx1v1cv1sf1lm1 .text.gteMVMVA_mx1v1cv0sf1lm1 .text.gteMVMVA_mx1v0cv1sf1lm1
    .text.gteMVMVA_mx1v0cv0sf1lm1 .text.gteMVMVA_mx0v3cv1sf1lm1 .text.gteMVMVA_mx0v3cv0sf1lm1
    .text.gteMVMVA_mx0v2cv1sf1lm1 .text.gteMVMVA_mx0v2cv0sf1lm1 .text.gteMVMVA_mx0v1cv1sf1lm1
    .text.gteMVMVA_mx0v1cv0sf1lm1 .text.gteMVMVA_mx0v0cv1sf1lm1 .text.gteMVMVA_mx0v0cv0sf1lm1
    .text.gteMVMVAn_sf1lm0 .text.gteMVMVA_mx1v3cv1sf1lm0 .text.gteMVMVA_mx1v3cv0sf1lm0
    .text.gteMVMVA_mx1v2cv1sf1lm0 .text.gteMVMVA_mx1v2cv0sf1lm0 .text.gteMVMVA_mx1v1cv1sf1lm0
    .text.gteMVMVA_mx1v1cv0sf1lm0 .text.gteMVMVA_mx1v0cv1sf1lm0 .text.gteMVMVA_mx1v0cv0sf1lm0
    .text.gteMVMVA_mx0v3cv1sf1lm0 .text.gteMVMVA_mx0v3cv0sf1lm0 .text.gteMVMVA_mx0v2cv1sf1lm0
    .text.gteMVMVA_mx0v2cv0sf1lm0 .text.gteMVMVA_mx0v1cv1sf1lm0 .text.gteMVMVA_mx0v1cv0sf1lm0
    .text.gteMVMVA_mx0v0cv1sf1lm0 .text.gteMVMVA_mx0v0cv0sf1lm0 .text.gteMVMVAn_sf0lm1
    .text.gteMVMVA_mx1v3cv1sf0lm1 .text.gteMVMVA_mx1v3cv0sf0lm1 .text.gteMVMVA_mx1v2cv1sf0lm1
    .text.gteMVMVA_mx1v2cv0sf0lm1 .text.gteMVMVA_mx1v1cv1sf0lm1 .text.gteMVMVA_mx1v1cv0sf0lm1
    .text.gteMVMVA_mx1v0cv1sf0lm1 .text.gteMVMVA_mx1v0cv0sf0lm1 .text.gteMVMVA_mx0v3cv1sf0lm1
    .text.gteMVMVA_mx0v3cv0sf0lm1 .text.gteMVMVA_mx0v2cv1sf0lm1 .text.gteMVMVA_mx0v2cv0sf0lm1
    .text.gteMVMVA_mx0v1cv1sf0lm1 .text.gteMVMVA_mx0v1cv0sf0lm1 .text.gteMVMVA_mx0v0cv1sf0lm1
    .text.gteMVMVA_mx0v0cv0sf0lm1 .text.gteMVMVAn_sf0lm0 .text.gteMVMVA_generic
    .text.gteMVMVA_mx1v3cv1sf0lm0 .text.gteMVMVA_mx1v3cv0sf0lm0 .text.gteMVMVA_mx1v2cv1sf0lm0
    .text.gteMVMVA_mx1v2cv0sf0lm0 .text.gteMVMVA_mx1v1cv1sf0lm0 .text.gteMVMVA_mx1v1cv0sf0lm0
    .text.gteMVMVA_mx1v0cv1sf0lm0 .text.gteMVMVA_mx1v0cv0sf0lm0 .text.gteMVMVA_mx0v3cv1sf0lm0
    .text.gteMVMVA_mx0v3cv0sf0lm0 .text.gteMVMVA_mx0v2cv1sf0lm0 .text.gteMVMVA_mx0v2cv0sf0lm0
    .text.gteMVMVA_mx0v1cv1sf0lm0 .text.gteMVMVA_mx0v1cv0sf0lm0 .text.gteMVMVA_mx0v0cv1sf0lm0
    .text.gteMVMVA_mx0v0cv0sf0lm0 .text.gteNCCT .text.gteNCCT_sf1lm1 .text.gteNCCT_sf1lm0
    .text.gteNCCT_sf0lm1 .text.gteNCCT_sf0lm0 .text.gteNCT .text.gteNCT_sf1lm1
    .text.gteNCT_sf1lm0 .text.gteNCT_sf0lm1 .text.gteNCT_sf0lm0 .text.gteNCS .text.gteNCS_sf1lm1
    .text.gteNCS_sf1lm0 .text.gteNCS_sf0lm1 .text.gteNCS_sf0lm0 .text.gteNCCS
    .text.gteNCCS_sf1lm1 .text.gteNCCS_sf1lm0 .text.gteNCCS_sf0lm1 .text.gteNCCS_sf0lm0
    .text.gteNCDT .text.gteNCDT_sf1lm1 .text.gteNCDT_sf1lm0 .text.gteNCDT_sf0lm1
    .text.gteNCDT_sf0lm0 .text.gteNCDS .text.gteNCDS_sf1lm1 .text.gteNCDS_sf1lm0
    .text.gteNCDS_sf0lm1 .text.gteNCDS_sf0lm0 .text.runColor3 .text.gteCC_sf1lm1
    .text.gteCC_sf1lm0 .text.gteCC_sf0lm1 .text.gteCC_sf0lm0 .text.gteCDP_sf1lm1
    .text.gteCDP_sf1lm0 .text.gteCDP_sf0lm1 .text.gteCDP_sf0lm0 .text.gteRTPS_sf0lm1
    .text.gteDCPL_sf0lm0 .text.gteDCPL_sf0lm1 .text.gteDCPL_sf1lm0 .text.gteDPCT_sf0lm0
    .text.gteDPCT_sf0lm1 .text.gteDPCT_sf1lm0 .text.gteSQR_sf0lm0 .text.gteSQR_sf0lm1
    .text.gteSQR_sf1lm0 .text.gteRTPT_sf1lm0 .text.gteRTPT_sf1lm1 .text.gteRTPT_sf0lm0
    .text.gteRTPT_sf0lm1 .text.gteOP_sf0lm0 .text.gteOP_sf0lm1 .text.gteOP_sf1lm0
    .text.gteRTPS_sf1lm0 .text.gteRTPS_sf1lm1 .text.gteRTPS_sf0lm0 .text.gteGPF_sf0lm0
    .text.gteGPF_sf0lm1 .text.gteGPF_sf1lm0 .text.gteGPL_sf0lm0 .text.gteGPL_sf0lm1
    .text.gteDPCS_sf1lm1 .text.gteINTPL_sf1lm1 .text.gteDPCS_sf0lm0 .text.gteDPCS_sf0lm1
    .text.gteDPCS_sf1lm0 .text.gteINTPL_sf0lm0 .text.gteINTPL_sf0lm1 .text.gteINTPL_sf1lm0
    .text.gteCheckStall .text.MFC2 .text.MTC2 .text.CTC2 .text.psx3d_record_rtps
    .text.psx3d_record_rtpt .text.gteGetHandler .text.gteDispatch .text.gteSQR_part_noshift
    .text.gteSQR_part_shift .text.gteOP_part_noshift .text.gteOP_part_shift
    .text.gteGPF_part_noshift .text.gteGPF_part_shift .text.gteGPL_part_noshift
    .text.gteGPL_part_shift .text.gteDPCS_part_noshift .text.gteDPCS_part_shift
    .text.gteINTPL_part_noshift .text.gteINTPL_part_shift .text.gteMACtoRGB
    .text.gteMVMVAbugged_nf .text.gteOP_sf1lm1_nf .text.gteSQR_sf1lm1_nf .text.gteAVSZ3_nf
    .text.gteAVSZ4_nf .text.gteGPF_sf1lm1_nf .text.gteGPL_sf1lm1_nf .text.gteMVMVAn_sf1lm1_nf
    .text.gteMVMVA_mx1v3cv1sf1lm1_nf .text.gteMVMVA_mx1v3cv0sf1lm1_nf
    .text.gteMVMVA_mx1v2cv1sf1lm1_nf .text.gteMVMVA_mx1v2cv0sf1lm1_nf
    .text.gteMVMVA_mx1v1cv1sf1lm1_nf .text.gteMVMVA_mx1v1cv0sf1lm1_nf
    .text.gteMVMVA_mx1v0cv1sf1lm1_nf .text.gteMVMVA_mx1v0cv0sf1lm1_nf
    .text.gteMVMVA_mx0v3cv1sf1lm1_nf .text.gteMVMVA_mx0v3cv0sf1lm1_nf
    .text.gteMVMVA_mx0v2cv1sf1lm1_nf .text.gteMVMVA_mx0v2cv0sf1lm1_nf
    .text.gteMVMVA_mx0v1cv1sf1lm1_nf .text.gteMVMVA_mx0v1cv0sf1lm1_nf
    .text.gteMVMVA_mx0v0cv1sf1lm1_nf .text.gteMVMVA_mx0v0cv0sf1lm1_nf .text.gteMVMVAn_sf1lm0_nf
    .text.gteMVMVA_mx1v3cv1sf1lm0_nf .text.gteMVMVA_mx1v3cv0sf1lm0_nf
    .text.gteMVMVA_mx1v2cv1sf1lm0_nf .text.gteMVMVA_mx1v2cv0sf1lm0_nf
    .text.gteMVMVA_mx1v1cv1sf1lm0_nf .text.gteMVMVA_mx1v1cv0sf1lm0_nf
    .text.gteMVMVA_mx1v0cv1sf1lm0_nf .text.gteMVMVA_mx1v0cv0sf1lm0_nf
    .text.gteMVMVA_mx0v3cv1sf1lm0_nf .text.gteMVMVA_mx0v3cv0sf1lm0_nf
    .text.gteMVMVA_mx0v2cv1sf1lm0_nf .text.gteMVMVA_mx0v2cv0sf1lm0_nf
    .text.gteMVMVA_mx0v1cv1sf1lm0_nf .text.gteMVMVA_mx0v1cv0sf1lm0_nf
    .text.gteMVMVA_mx0v0cv1sf1lm0_nf .text.gteMVMVA_mx0v0cv0sf1lm0_nf .text.gteMVMVAn_sf0lm1_nf
    .text.gteMVMVA_mx1v3cv1sf0lm1_nf .text.gteMVMVA_mx1v3cv0sf0lm1_nf
    .text.gteMVMVA_mx1v2cv1sf0lm1_nf .text.gteMVMVA_mx1v2cv0sf0lm1_nf
    .text.gteMVMVA_mx1v1cv1sf0lm1_nf .text.gteMVMVA_mx1v1cv0sf0lm1_nf
    .text.gteMVMVA_mx1v0cv1sf0lm1_nf .text.gteMVMVA_mx1v0cv0sf0lm1_nf
    .text.gteMVMVA_mx0v3cv1sf0lm1_nf .text.gteMVMVA_mx0v3cv0sf0lm1_nf
    .text.gteMVMVA_mx0v2cv1sf0lm1_nf .text.gteMVMVA_mx0v2cv0sf0lm1_nf
    .text.gteMVMVA_mx0v1cv1sf0lm1_nf .text.gteMVMVA_mx0v1cv0sf0lm1_nf
    .text.gteMVMVA_mx0v0cv1sf0lm1_nf .text.gteMVMVA_mx0v0cv0sf0lm1_nf .text.gteMVMVAn_sf0lm0_nf
    .text.gteMVMVA_generic_nf .text.gteMVMVA_mx1v3cv1sf0lm0_nf .text.gteMVMVA_mx1v3cv0sf0lm0_nf
    .text.gteMVMVA_mx1v2cv1sf0lm0_nf .text.gteMVMVA_mx1v2cv0sf0lm0_nf
    .text.gteMVMVA_mx1v1cv1sf0lm0_nf .text.gteMVMVA_mx1v1cv0sf0lm0_nf
    .text.gteMVMVA_mx1v0cv1sf0lm0_nf .text.gteMVMVA_mx1v0cv0sf0lm0_nf
    .text.gteMVMVA_mx0v3cv1sf0lm0_nf .text.gteMVMVA_mx0v3cv0sf0lm0_nf
    .text.gteMVMVA_mx0v2cv1sf0lm0_nf .text.gteMVMVA_mx0v2cv0sf0lm0_nf
    .text.gteMVMVA_mx0v1cv1sf0lm0_nf .text.gteMVMVA_mx0v1cv0sf0lm0_nf
    .text.gteMVMVA_mx0v0cv1sf0lm0_nf .text.gteMVMVA_mx0v0cv0sf0lm0_nf .text.gteNCCT_sf1lm1_nf
    .text.gteNCCT_sf1lm0_nf .text.gteNCCT_sf0lm1_nf .text.gteNCCT_sf0lm0_nf
    .text.gteNCT_sf1lm1_nf .text.gteNCT_sf1lm0_nf .text.gteNCT_sf0lm1_nf .text.gteNCT_sf0lm0_nf
    .text.gteNCS_sf0lm0_nf .text.gteNCCS_sf1lm1_nf .text.gteNCCS_sf1lm0_nf
    .text.gteNCCS_sf0lm1_nf .text.gteNCCS_sf0lm0_nf .text.gteNCDT_sf1lm1_nf
    .text.gteNCDT_sf1lm0_nf .text.gteNCDT_sf0lm1_nf .text.gteNCDT_sf0lm0_nf
    .text.gteNCDS_sf1lm1_nf .text.gteNCDS_sf1lm0_nf .text.gteNCDS_sf0lm1_nf
    .text.gteNCDS_sf0lm0_nf .text.gteCDP_sf0lm0_nf .text.gteRTPS_sf1lm1_nf .text.gteNCLIP_nf
    .text.gteSQR_sf0lm0_nf .text.gteSQR_sf0lm1_nf .text.gteSQR_sf1lm0_nf .text.gteDCPL_sf1lm0_nf
    .text.gteOP_sf0lm0_nf .text.gteOP_sf0lm1_nf .text.gteOP_sf1lm0_nf .text.gteGPL_sf0lm0_nf
    .text.gteGPL_sf0lm1_nf .text.gteGPF_sf0lm0_nf .text.gteGPF_sf0lm1_nf .text.gteGPF_sf1lm0_nf
    .text.gteRTPT_sf0lm0_nf .text.gteRTPT_sf0lm1_nf .text.gteRTPT_sf1lm0_nf
    .text.gteRTPT_sf1lm1_nf .text.gteGPL_sf1lm0_nf .text.gteDPCT_sf1lm1_nf
    .text.gteDPCT_sf0lm0_nf .text.gteDPCT_sf0lm1_nf .text.gteDPCT_sf1lm0_nf
    .text.gteRTPS_sf0lm0_nf .text.gteRTPS_sf0lm1_nf .text.gteRTPS_sf1lm0_nf
    .text.gteDPCS_sf1lm1_nf .text.gteINTPL_sf1lm1_nf .text.gteDPCS_sf0lm0_nf
    .text.gteDPCS_sf0lm1_nf .text.gteDPCS_sf1lm0_nf .text.gteINTPL_sf0lm0_nf
    .text.gteINTPL_sf0lm1_nf .text.gteINTPL_sf1lm0_nf .text.gteDCPL_sf1lm1_nf
    .text.gteDCPL_sf0lm0_nf .text.gteDCPL_sf0lm1_nf .text.gteNCS_sf1lm1_nf
    .text.gteNCS_sf1lm0_nf .text.gteNCS_sf0lm1_nf .text.gteCC_sf1lm1_nf .text.gteCC_sf1lm0_nf
    .text.gteCC_sf0lm1_nf .text.gteCC_sf0lm0_nf .text.gteCDP_sf1lm1_nf .text.gteCDP_sf1lm0_nf
    .text.gteCDP_sf0lm1_nf .text.gteGetHandler_nf .text.gteMACtoRGB_nf .text.DIVIDE
    .text.generate_exception .text.needed_again .text.alloc_all .text.set_jump_target
    .text.literal_pool .text.c2op_ncct_nf .text.pass_args .text.hlecall_bad
    .text.get_final_value .text.match_bt .text.ndrc_vsync1_skip .text.ndrc_vpoll_skip
    .text.movie_wait_skip .text.ndrc_vwait_skip .text.addr_cmp .text.pass1b_bt
    .text.pass2b_unneeded_regs .text.pass2a_unneeded .text.evict_alloc_reg .text.make_rregs
    .text.pass6_clean_registers_r .text.disassemble_one .text.do_vsync .text.alloc_reg
    .text.pass4_cull_unused_regs .text.resolve_const_io .text.idle_addr_available
    .text.c2op_get_handler_nf .text.get_ptr_mem_type .text.get_source_start
    .text.block_info_new.part.0 .text.alloc_arm_reg.constprop.0 .text.alloc_reg_temp.constprop.0
    .text.get_direct_memhandler.constprop.0 .text.literal_pool_jumpover.constprop.0
    .text.pass5b_preallocate2 .text.end_tcache_write .text.get_trampoline .text.emit_loadreg
    .text.load_all_regs .text.load_needed_regs .text.loop_preload .text.shiftimm_assemble
    .text.block_clear_jump_outs .text.load_regs_bt.isra.0 .text.emit_jcc .text.emit_jmp
    .text.wb_dirtys .text.ndrc_add_jump_out .text.speculate_register_values
    .text.unlink_jumps_vaddr_range .text.invalidate_block .text.clear_tcache_space
    .text.start_tcache_write_reserve .text.load_regs .text.emit_orimm.part.0
    .text.emit_xorimm.part.0 .text.idle_loop_check .text.emit_testimm .text.check_addr
)

/* Measured entry: pass1a_disassemble at 0x13dfdc. */
. = 0x3dfdc;

*pcsx_rearmed_libretro_ctr.a:(
    .text.pass1a_disassemble
)
*pcsx_rearmed_libretro_ctr.a:(.text.movie_wait_assemble)
*pcsx_rearmed_libretro_ctr.a:(.text.invalidate_range_.isra.0)

/* Measured entry: ndrc_write_invalidate_one at 0x13f5fc. */
. = 0x3f5fc;

*pcsx_rearmed_libretro_ctr.a:(
    .text.ndrc_write_invalidate_one .text.ndrc_write_invalidate_many .text.block_info_finish
    .text.wb_register .text.store_regs_bt .text.emit_andimm.part.0 .text.mov_loadtype_adj
    .text.cop2_put_dreg
)

/* Measured entry: wb_invalidate at 0x140064. */
. = 0x40064;

*pcsx_rearmed_libretro_ctr.a:(
    .text.wb_invalidate .text.emit_addimm.part.0 .text.do_store_word.constprop.0
    .text.do_store_hword.constprop.0 .text.emit_movimm .text.emit_cmpimm .text.do_mfc2_31_one
    .text.cop2_get_dreg .text.do_store_smc_check.part.0 .text.emit_cmov2imm_e_ne_compact
    .text.multdiv_assemble_arm .text.exception_assemble .text.new_dynarec_test
    .text.call_c_cpu_handler.isra.0 .text.c2op_call_rgb_func .text.pass5a_preallocate1
    .text.mov_alloc .text.c2ls_alloc .text.emit_addimm_and_set_flags3 .text.do_cc.isra.0
    .text.idle_addr_assemble .text.store_alloc .text.shift_alloc.part.0 .text.multdiv_alloc
    .text.load_alloc .text.emit_slti32 .text.emit_sltiu32 .text.storelr_assemble
    .text.shiftimm_alloc .text.alu_alloc .text.do_read_slow.isra.0 .text.emit_movimm_from
    .text.load_consts .text.idle_loop_assemble .text.do_write_slow .text.cop0_alloc
    .text.vsync_hack_assemble .text.cop2_alloc .text.address_generation .text.imm16_alloc
    .text.delayslot_alloc .text.cop2_do_stall_check .text.cop2_assemble .text.c2op_prologue
    .text.multdiv_do_stall .text.inline_readstub .text.pass3_register_alloc .text.cop0_assemble
    .text.c2op_assemble .text.imm16_assemble .text.emit_fastpath_cmp_jump.constprop.0
    .text.store_assemble .text.loadlr_assemble .text.load_assemble .text.c2ls_assemble
    .text.alu_assemble .text.assemble .text.rjump_assemble .text.ds_assemble_entry
    .text.ujump_assemble .text.do_dynr2_cold_stub
)

/* Emitters without a measured place of their own, in what the block compiler
 * no longer needs of this slot. */
*pcsx_rearmed_libretro_ctr.a:(
    .text.emit_fastpath_cmp_jump .text.do_store_smc_check .text.cop2_get_dreg.part.0
    .text.shiftimm_assemble.part.0 .text.emit_loadreg.part.0 .text.guess_mem_type .text.dynr2_add_cold
    .text.store_needs_smc_check .text.emit_movzwl_indexed .text.emit_writehword_indexed
    .text.emit_readword_indexed .text.emit_movzbl_indexed .text.emit_writeword_indexed
    .text.emit_writebyte_indexed .text.literal_pool_jumpover .text.add_stub .text.do_clear_cache
    .text.mark_clear_cache .text.emit_probe_spad .text.genimm .text.emit_smc_load
    .text.dynr2_plain_mem .text.get_host_reglist .text.internal_branch .text.emit_addimm
    .text.get_reg_temp .text.emit_mov .text.emit_rorimm .text.do_store_byte .text.emit_jne
    .text.get_ro_reg.constprop.0 .text.do_load_word .text.dynr2_snap_restore
    .text.dynr2_snap_save .text.wb_valid .text.regmap_diff .text.regmap_used .text.enter_regmap .text.load_reg .text.save_regs .text.restore_regs
)

/* Measured entry: new_recompile_block_ at 0x1525b4. */
. = 0x525b4;

*pcsx_rearmed_libretro_ctr.a:(
    .text.new_recompile_block_
)

/* Measured entry: new_recompile_block at 0x15563c, with the block lookup behind it. */
. = 0x5563c;

*pcsx_rearmed_libretro_ctr.a:(
    .text.new_recompile_block .text.get_addr .text.ndrc_get_addr_ht
    .text.new_dyna_clear_cache .text.ndrc_get_addr_ht_param .text.new_dynarec_invalidate_range
    .text.new_dynarec_quick_check_range .text.new_dynarec_invalidate_all_pages
)

/* Measured entry: ndrc_patch_link at 0x155e00. */
. = 0x55e00;

*pcsx_rearmed_libretro_ctr.a:(
    .text.ndrc_patch_link .text.new_dynarec_clear_full .text.new_dynarec_init
    .text.new_dynarec_cleanup .text.new_dynarec_save_blocks .text.new_dynarec_load_blocks
    .text.new_dynarec_print_stats .text.new_dynarec_estimate_stack_size
)

/* Measured entry: write_mem_dummy at 0x157488, then the memory handlers and the sound mixer. */
. = 0x57488;

*pcsx_rearmed_libretro_ctr.a:(
    .text.write_mem_dummy
    .text.io_spu_read8_even .text.io_spu_read8_odd .text.io_spu_read16 .text.io_spu_read32
    .text.io_spu_write8_even .text.io_spu_write32 .text.read_biu .text.write_biu
    .text.io_write_force32_1014 .text.io_write_force32_1060 .text.io_write_force32_1080
    .text.io_write_force32_1090 .text.io_write_force32_10a0 .text.io_write_force32_10b0
    .text.io_write_force32_10c0 .text.io_write_force32_10e0 .text.io_rcnt_read8_count0odd
    .text.io_rcnt_read8_count1odd .text.io_rcnt_read8_count2odd .text.io_read_sio16
    .text.io_write_sio16 .text.io_rcnt_write_target2 .text.io_rcnt_write_target1
    .text.io_rcnt_write_target0 .text.io_rcnt_write_count2 .text.io_rcnt_write_count1
    .text.io_rcnt_write_count0 .text.io_rcnt_read8_target2odd .text.io_rcnt_read8_target1odd
    .text.io_rcnt_read8_target0odd .text.io_rcnt_read_target2 .text.io_rcnt_read_target1
    .text.io_rcnt_read_target0 .text.io_rcnt_read8_mode2odd .text.io_rcnt_read8_mode1odd
    .text.io_rcnt_read8_mode0odd .text.io_rcnt_read_mode2 .text.io_rcnt_read_mode1
    .text.io_rcnt_read_mode0 .text.map_item_.part.0 .text.write_mem_ro .text.io_spu_write8_odd
    .text.io_read_sio32 .text.io_spu_write16 .text.new_dyna_pcsx_mem_isolate.part.0
    .text.map_rcnt_rcount0 .text.io_rcnt_write_mode0 .text.map_rcnt_rcount1
    .text.io_rcnt_write_mode1 .text.map_rcnt_rcount2 .text.io_rcnt_write_mode2
    .text.new_dyna_pcsx_mem_isolate .text.new_dyna_pcsx_mem_load_state
    .text.pcsxmem_is_handler_dynamic .text.new_dyna_pcsx_mem_init .text.new_dyna_pcsx_mem_reset
    .text.new_dyna_pcsx_mem_shutdown .text.mixed_execute_block .text.ari64_thread_shutdown
    .text.ari64_shutdown .text.ari64_thread_init .text.ari64_compile_thread .text.ari64_execute
    .text.ari64_thread_sync .text.ari64_apply_config .text.ari64_init .text.ari64_clear
    .text.mixed_clear .text.ari64_execute_threaded_slow .text.ari64_execute_threaded_once
    .text.ari64_execute_threaded_block .text.ari64_execute_threaded .text.ari64_execute_block
    .text.ari64_notify .text.mixed_notify .text.ari64_reset .text.ndrc_freeze .text.pcsx_mtc0
    .text.pcsx_mtc0_ds .text.SPUreadDMAMem .text.SPUwriteDMAMem .text.DoFreeze .text.SoundOff
    .text.SPUwriteRegister .text.SPUreadRegister .text.MixADSR .text.StartSoundMain
    .text.decode_block_data .text.do_decode_bufs .text.decode_block_work .text.MixREVERB_off
    .text.init_spu_thread .text.FeedXA.part.0 .text.do_lsfr_samples.constprop.0
    .text.do_samples_fmod.constprop.0 .text.do_samples_cubic.constprop.0
    .text.do_samples_simple.constprop.0 .text.do_samples_nointerp.constprop.0
    .text.MixCD.constprop.0 .text.MixREVERB.constprop.0 .text.do_samples_finish.isra.0
    .text.exit_spu_thread .text.do_samples_gauss .text.do_channel_work .text.sync_worker_thread
    .text.spu_worker_thread .text.skip_block .text.do_samples_skip .text.queue_channel_work
    .text.decode_block .text.FeedXA .text.FeedCDDA .text.check_irq_io .text.do_irq_io
    .text.do_samples .text.schedule_next_irq .text.SPUasync .text.SPUplayADPCMchannel
    .text.SPUplayCDDAchannel .text.SPUsetCDvol .text.SPUfreeze .text.SPUinit .text.SPUopen
    .text.SPUclose .text.SPUshutdown .text.SPUconfigure .text.SPUregisterCallback
    .text.SPUregisterScheduleCb .text.SetupSound .text.update_width .text.update_height
    .text.check_screen_intersect .text.check_draw_to_display .text.finish_vram_transfer
    .text.start_vram_transfer .text.psx3d_smart_decide.constprop.0 .text.decide_frameskip
    .text.frameskip_prepare_noskip .text.do_cmd_list_skip .text.GPUshutdown .text.cpy_mask
    .text.do_vram_io.constprop.0 .text.do_vram_copy_pre .text.do_vram_copy .text.do_cmd_buffer_
    .text.do_cmd_buffer .text.do_cmd_reset .text.do_reset .text.GPUinit .text.flush_cmd_buffer
    .text.get_gpu_info .text.GPUwriteStatus .text.GPUwriteDataMem .text.GPUwriteData
)

/* Measured entry: GPUdmaChain at 0x1621e4. */
. = 0x621e4;

*pcsx_rearmed_libretro_ctr.a:(
    .text.GPUdmaChain .text.GPUreadDataMem .text.GPUreadData .text.GPUreadStatus .text.GPUfreeze
    .text.GPUvBlank .text.GPUgetScreenInfo .text.GPUrearmedCallbacks .text.check_mode_change
    .text.unlikely.cpu_scanout_flip .text.vout_init .text.vout_finish .text.vout_update
    .text.vout_blank .text.GPUopen .text.GPUclose .text.vout_set_config .text.do_add_pos
    .text.do_notify_screen_change .text.sync_pica_ecmds .text.psx_gpu_async_free
    .text.gpu_async_thread .text.add_draw_area_e .text.do_add_with_wait
    .text.gpu_async_sync_nocheck.isra.0 .text.gpu_async_try_dma
    .text.gpu_async_notify_screen_change .text.gpu_async_set_interlace .text.gpu_async_sync
    .text.gpu_async_call .text.gpu_async_sync_scanout .text.gpu_async_try_delayed_flip
    .text.gpu_async_do_cmd_list .text.gpu_async_sync_ecmds .text.gpu_async_stop
    .text.gpu_async_enable .text.unlikely.rtt_old .text.unlikely.tiled .text.unlikely.pixel_5551
    .text.apply_fill .text.settle_fills .text.unlikely.all_marked .text.unlikely.block_stamp
    .text.unlikely.fine_stamp .text.unlikely.palette_sum .text.unhash .text.cells_rect
    .text.drop_entry .text.unlikely.to_gpu .text.set_ex .text.pica_drop_fills_local
    .text.unlikely.phase_begin_sample .text.unlikely.phase_end_sample .text.unlikely.apply_base
    .text.unlikely.clear_tex_cache .text.unlikely.pica_probe_local
    .text.unlikely.pica_stats_local .text.unlikely.clip_round .text.unlikely.clip_tris
    .text.unlikely.cache_valid .text.unlikely.texel_rgba.part.0
    .text.unlikely.set_area.constprop.0 .text.unlikely.apply_state_impl .text.thread_noop
    .text.unlikely.grow_known .text.unlikely.mark_drawn_fine .text.flush_current.part.0
    .text.mark_vram.part.0 .text.mark_drawn_slow .text.mark_drawn .text.flush
    .text.unlikely.push_to_target .text.pica_frame_started_local .text.unlikely.gpu_sync
    .text.unlikely.send_early .text.unlikely.alloc_verts_slow .text.unlikely.alloc_verts
    .text.defer_verts .text.unlikely.use_state_changed .text.use_state
    .text.pica_display_changed_local .text.display_changed_on_thread .text.effect_verts
    .text.pica_flip_local .text.texture_idle.isra.0 .text.unlikely.take_rect
    .text.unlikely.texture_new .text.gpu_idle .text.unlikely.activate_rtt
    .text.unlikely.readback_fine .text.unlikely.readback_part_impl .text.pica_dump_vram_local
    .text.pica_readback_rect_local .text.unlikely.cpu_scanout_on_thread
    .text.unlikely.decode_rect_impl .text.texture_for_slow .text.texture_for_impl
    .text.emit_tris .text.emit_quad_tris .text.unlikely.draw_poly_slow .text.draw_poly_impl
    .text.emit_quad .text.fill_rect .text.unlikely.draw_line .text.unlikely.line_cmd
)

/* Measured entry: sprite at 0x16f1bc. */
. = 0x6f1bc;

*pcsx_rearmed_libretro_ctr.a:(
    .text.sprite .text.unlikely.draw_rect_impl
)

/* All remaining PS1 code keeps its archive order. */
*pcsx_rearmed_libretro_ctr.a:(.text.*)

/* Keep the following menu pack identical to the integration build. */
. = MAX(., 0x9f924);
