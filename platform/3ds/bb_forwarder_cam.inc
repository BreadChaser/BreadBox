// 3DS camera session lifecycle for Home Menu shortcut photo/QR capture.
// Included by platform/3ds/bb_forwarder_media_3ds.c and tests/forwarder/camera.c.

static void cam_teardown(void)
{
	CAMU_StopCapture(PORT_CAM1);
	CAMU_ClearBuffer(PORT_CAM1);
	CAMU_Activate(SELECT_NONE);
	camExit();
}

static void cam_close_internal(void)
{
	if (!rt || !rt->cam_active)
		return;
	cam_teardown();
	rt->cam_active = false;
}

static void cam_close(void)
{
	if (!rt)
		return;
	rt->cam_suspended = false;
	cam_close_internal();
}

static void fw_media_apt_cb(APT_HookType hook, void *param)
{
	(void)param;
	if (!rt)
		return;
	if ((hook == APTHOOK_ONSUSPEND || hook == APTHOOK_ONSLEEP || hook == APTHOOK_ONEXIT) && rt->cam_active) {
		rt->cam_suspended = true;
		cam_close_internal();
	}
}

static bool cam_open(unsigned *w, unsigned *h)
{
	if (!rt || !w || !h)
		return false;
	rt->cam_suspended = false;
	cam_close_internal();
	Result rc = 0;
	int step = 0;
	for (int attempt = 0; attempt <= 4; ++attempt) {
		step = 0;
		rc = camInit();
		if (R_SUCCEEDED(rc)) {
			step = 1;  rc = CAMU_SetSize(SELECT_OUT1, SIZE_QVGA, CONTEXT_A);
			if (R_SUCCEEDED(rc)) { step = 2;  rc = CAMU_SetOutputFormat(SELECT_OUT1, OUTPUT_RGB_565, CONTEXT_A); }
			if (R_SUCCEEDED(rc)) { step = 3;  rc = CAMU_SetFrameRate(SELECT_OUT1, FRAME_RATE_15); }
			if (R_SUCCEEDED(rc)) { step = 4;  rc = CAMU_SetNoiseFilter(SELECT_OUT1, true); }
			if (R_SUCCEEDED(rc)) { step = 5;  rc = CAMU_SetAutoExposure(SELECT_OUT1, true); }
			if (R_SUCCEEDED(rc)) { step = 6;  rc = CAMU_SetAutoWhiteBalance(SELECT_OUT1, true); }
			if (R_SUCCEEDED(rc)) { step = 7;  rc = CAMU_SetTrimming(PORT_CAM1, false); }
			if (R_SUCCEEDED(rc)) { step = 8;  rc = CAMU_GetMaxBytes(&rt->cam_transfer_bytes, 320, 240); }
			if (R_SUCCEEDED(rc)) { step = 9;  rc = CAMU_SetTransferBytes(PORT_CAM1, rt->cam_transfer_bytes, 320, 240); }
			if (R_SUCCEEDED(rc)) { step = 10; rc = CAMU_Activate(SELECT_OUT1); }
			if (R_SUCCEEDED(rc)) { step = 11; rc = CAMU_ClearBuffer(PORT_CAM1); }
			if (R_SUCCEEDED(rc)) {
				rt->cam_active = true;
				*w = 320;
				*h = 240;
				return true;
			}
			cam_teardown();
		}
		if (attempt < 4) {
			log_printf("forwarder: cam_open retry %d step=%d rc=%08lx\n",
				attempt + 1, step, (unsigned long)(uint32_t)rc);
			if (!aptMainLoop())
				break;
			svcSleepThread(150000000LL);
			if (!aptMainLoop())
				break;
		}
	}
	log_printf("forwarder: cam_open failed step=%d rc=%08lx\n", step, (unsigned long)(uint32_t)rc);
	return false;
}

static bool cam_capture(uint16_t *rgb565_out, unsigned w, unsigned h)
{
	if (!rt || !rgb565_out || w != 320u || h != 240u)
		return false;
	if (rt->cam_suspended) {
		unsigned rw = 0, rh = 0;
		rt->cam_suspended = false;
		if (!cam_open(&rw, &rh) || rw != w || rh != h)
			return false;
	}
	if (!rt->cam_active)
		return false;
	for (int attempt = 0; attempt < 2; ++attempt) {
		if (attempt > 0) {
			unsigned rw = 0, rh = 0;
			if (!aptMainLoop() || !cam_open(&rw, &rh) || rw != w || rh != h)
				return false;
		}
		CAMU_ClearBuffer(PORT_CAM1);
		Handle ev = 0;
		u32 bytes = w * h * 2u;
		Result rc = CAMU_SetReceiving(&ev, rgb565_out, PORT_CAM1, bytes, (s16)rt->cam_transfer_bytes);
		if (R_FAILED(rc)) {
			log_printf("forwarder: cam_capture SetReceiving failed attempt=%d rc=%08lx\n",
				attempt + 1, (unsigned long)(uint32_t)rc);
			continue;
		}
		rc = CAMU_StartCapture(PORT_CAM1);
		if (R_FAILED(rc)) {
			svcCloseHandle(ev);
			CAMU_StopCapture(PORT_CAM1);
			log_printf("forwarder: cam_capture StartCapture failed attempt=%d rc=%08lx\n",
				attempt + 1, (unsigned long)(uint32_t)rc);
			continue;
		}
		// A stalled camera times out (a positive result that R_SUCCEEDED accepts): no frame arrived.
		bool ok = bb_wait_event_close(ev, 1000000000LL);
		CAMU_StopCapture(PORT_CAM1);
		if (ok)
			return true;
		log_printf("forwarder: cam_capture wait timeout attempt=%d\n", attempt + 1);
	}
	return false;
}
