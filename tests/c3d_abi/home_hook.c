// What C3Di_AptEventHook of the pinned citro3d does with the render queue on suspend and restore. A file of its own, so
// that the app's link options decide which functions it reaches.
void C3Di_RenderQueueDisableVBlank(void);
void C3Di_RenderQueueEnableVBlank(void);
void home_and_back(void);
void home_and_back(void) { C3Di_RenderQueueDisableVBlank(); C3Di_RenderQueueEnableVBlank(); }
