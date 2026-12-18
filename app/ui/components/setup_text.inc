static BB_MENU_CODE void setup_text(float x, float y, float size, uint32_t ink, bool right, const char *text)
{
 ui_text_ex(NULL, x, y, size, ink, right ? C2D_AlignRight : (unsigned)false, text);
}
