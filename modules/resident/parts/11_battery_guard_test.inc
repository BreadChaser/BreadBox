static void test_part_battery_guard(const bb_resident_exports *exp)
{
 static const bb_save_ops ops = {.battery = m_pin_battery, .state_load = m_pin_load};
 unsigned char card[sizeof(pin_ram)], image[sizeof(pin_ram)];
 memset(card, 3, sizeof(card));
 memcpy(pin_ram, card, sizeof(pin_ram));
 pin_session = &ops;
 pin_durable = exp->battery_guard->crc(0, card, sizeof(card));
 assert(pin_durable == crc32(0, card, sizeof(card)) && pin_session != &ops);
 assert(exp->battery_guard->rewind_arm() && pin_flushes == 0);

 const safe_format_t format = {0};
 safe_info_t info = {0};
 pin_state.header.bytes = sizeof(pin_state.image);
 assert(exp->battery_guard->state_file("/mock/old.state", &format, 0, &info) == &pin_state.header);
 assert(info.bytes == sizeof(pin_state));
 assert(pin_session->state_load(pin_state.image, 0, false) == BB_STATE_OTHER);
 assert(exp->battery_guard->image_adopt(pin_ram, card, sizeof(card)) == pin_ram);
 assert(exp->battery_guard->history_add("game", HIST_SAVE, ".sav", card, sizeof(card)));
 assert(!pin_exists && pin_ring_writes == 1);

 pin_accept_state = true;
 assert(exp->battery_guard->state_file("/mock/old.state", &format, 0, &info) == &pin_state.header);
 assert(pin_session->state_load(pin_state.image, 0, false) == BB_STATE_OK);
 memset(pin_ram, 1, sizeof(pin_ram));
 assert(exp->battery_guard->image_adopt(pin_ram, card, sizeof(card)) == pin_ram);
 assert(!memcmp(pin_ram, card, sizeof(card)));
 assert(exp->battery_guard->image_copy(image, pin_ram, sizeof(image)) == image);
 assert(image[0] == (unsigned char)(card[0] ^ 0xff) && !memcmp(image + 1, card + 1, sizeof(image) - 1));
 assert(!exp->battery_guard->history_add("game", HIST_SAVE, ".sav", card, sizeof(card)));
 assert(!pin_exists && pin_ring_writes == 1);
 pin_can_write = true;
 assert(exp->battery_guard->history_add("game", HIST_SAVE, ".sav", card, sizeof(card)));
 assert(pin_exists && !memcmp(pin_backup, card, sizeof(card)) && pin_ring_writes == 2);
 exp->battery_guard->image_copy(image, pin_ram, sizeof(image));
 assert(!memcmp(image, card, sizeof(image)));

 pin_ram[0] = 9;
 assert(!exp->battery_guard->rewind_arm() && pin_flushes == 1);
 pin_can_flush = true;
 assert(exp->battery_guard->rewind_arm() && pin_flushes == 2);
 exp->battery_guard->image_copy(image, pin_ram, sizeof(image));
 assert(image[0] == (unsigned char)(pin_ram[0] ^ 0xff));
 pin_session = &ops;
}
