/* SPDX-License-Identifier: GPL-2.0-or-later */
#define GBC_CH_ENVELOPE 1u
#define GBC_CH_SWEEP    2u

#define GBC_NOISE_WRAP_FULL (32767u << 16)
#define GBC_NOISE_WRAP_HALF (126u << 16)

#define GBA_SOUND_HELPER_SEC __attribute__((noinline))

static GBA_SOUND_HELPER_SEC int gbc_sound_step_counters(
  gbc_sound_struct *gs, fixed16_16 *frequency_step,
  s32 *volume_left, s32 *volume_right,
  u32 master_l, u32 master_r, u32 flags)
{
  if (gs->length_status)
  {
    u32 length_ticks = gs->length_ticks - 1;
    gs->length_ticks = length_ticks;

    if (length_ticks == 0)
    {
      gs->active_flag = 0;
      return 1;
    }
  }

  if ((flags & GBC_CH_ENVELOPE) && gs->envelope_status)
  {
    u32 envelope_ticks = gs->envelope_ticks - 1;
    u32 envelope_volume = gs->envelope_volume;

    if (envelope_ticks == 0)
    {
      if (gs->envelope_direction)
      {
        if (envelope_volume != 15)
          envelope_volume = gs->envelope_volume + 1;
      }
      else
      {
        if (envelope_volume != 0)
          envelope_volume = gs->envelope_volume - 1;
      }

      {
        u32 env = gbc_sound_envelope_volume_table[envelope_volume];
        *volume_left  = (s32)(env * master_l);
        *volume_right = (s32)(env * master_r);
      }

      gs->envelope_volume = envelope_volume;
      gs->envelope_ticks = gs->envelope_initial_ticks;
    }
    else
      gs->envelope_ticks = envelope_ticks;
  }

  if ((flags & GBC_CH_SWEEP) && gs->sweep_status)
  {
    u32 sweep_ticks = gs->sweep_ticks - 1;

    if (sweep_ticks == 0)
    {
      u32 rate = gs->rate;

      if (gs->sweep_direction)
        rate = rate - (rate >> gs->sweep_shift);
      else
        rate = rate + (rate >> gs->sweep_shift);

      if (rate > 2047)
      {
        gs->active_flag = 0;
        return 1;
      }

      *frequency_step = psg_tone_step(rate);
      gs->frequency_step = *frequency_step;
      gs->rate = rate;

      sweep_ticks = gs->sweep_initial_ticks;
    }
    gs->sweep_ticks = sweep_ticks;
  }

  return 0;
}

static inline u32 gbc_chunk_until_tick(u32 rem, fixed16_16 tick_counter, fixed16_16 tick_step)
{
  u32 need;
  if (tick_counter > 0xFFFFu)
    return 1u;
  if (tick_step == 0)
    return rem;
  if ((tick_step & (tick_step - 1u)) == 0)
    need = (0xFFFFu - tick_counter + tick_step) >> __builtin_ctz(tick_step);
  else
    need = (0x10000u - tick_counter + tick_step - 1u) / tick_step;
  return rem < need ? rem : need;
}

static GBA_SOUND_HELPER_SEC void gbc_sound_render_table(
  gbc_sound_struct *gs, const s8 *sample_data, u32 len_mask,
  u32 buffer_ticks, u32 flags, u32 master_l, u32 master_r)
{
  u32 status = gs->status;
  u32 buffer_index = gbc_sound_buffer_index;
  fixed16_16 sample_index = gs->sample_index;
  fixed16_16 frequency_step = gs->frequency_step;
  fixed16_16 tick_counter = gs->tick_counter;
  fixed16_16 tick_step = gbc_sound_tick_step;
  u32 vol_base = (flags & GBC_CH_ENVELOPE)
    ? gbc_sound_envelope_volume_table[gs->envelope_volume]
    : gs->wave_volume;
  s32 volume_left  = (s32)(vol_base * master_l);
  s32 volume_right = (s32)(vol_base * master_r);
  u32 rem = buffer_ticks;

  if (status < GBC_SOUND_RIGHT || status > GBC_SOUND_LEFTRIGHT || !rem)
    return;

  while (rem)
  {
    u32 chunk = gbc_chunk_until_tick(rem, tick_counter, tick_step);
    u32 i;
    rem -= chunk;

    if (status == GBC_SOUND_LEFTRIGHT)
    {
      if (volume_left == volume_right)
      {
        for (i = 0; i < chunk; i++)
        {
          s32 cur = sample_data[(sample_index >> 16) & len_mask];
          s32 out = (cur * volume_left + (1 << 17)) >> 18;
          sound_buffer[buffer_index + 1] += out;
          sound_buffer[buffer_index]     += out;
          sample_index += frequency_step;
          buffer_index = (buffer_index + 2) & BUFFER_SIZE_MASK;
        }
      }
      else
      {
        for (i = 0; i < chunk; i++)
        {
          s32 cur = sample_data[(sample_index >> 16) & len_mask];
          sound_buffer[buffer_index + 1] += (cur * volume_right + (1 << 17)) >> 18;
          sound_buffer[buffer_index]     += (cur * volume_left  + (1 << 17)) >> 18;
          sample_index += frequency_step;
          buffer_index = (buffer_index + 2) & BUFFER_SIZE_MASK;
        }
      }
    }
    else if (status == GBC_SOUND_LEFT)
    {
      for (i = 0; i < chunk; i++)
      {
        s32 cur = sample_data[(sample_index >> 16) & len_mask];
        sound_buffer[buffer_index] += (cur * volume_left + (1 << 17)) >> 18;
        sample_index += frequency_step;
        buffer_index = (buffer_index + 2) & BUFFER_SIZE_MASK;
      }
    }
    else if (status == GBC_SOUND_RIGHT)
    {
      for (i = 0; i < chunk; i++)
      {
        s32 cur = sample_data[(sample_index >> 16) & len_mask];
        sound_buffer[buffer_index + 1] += (cur * volume_right + (1 << 17)) >> 18;
        sample_index += frequency_step;
        buffer_index = (buffer_index + 2) & BUFFER_SIZE_MASK;
      }
    }

    tick_counter += chunk * tick_step;
    if (tick_counter > 0xFFFFu)
    {
      if (gbc_sound_step_counters(gs, &frequency_step, &volume_left, &volume_right,
                                  master_l, master_r, flags))
        break;
      tick_counter &= 0xFFFFu;
    }
  }

  gs->sample_index = sample_index;
  gs->tick_counter = tick_counter;
}

static GBA_SOUND_HELPER_SEC void gbc_sound_render_noise_ch(
  gbc_sound_struct *gs, const u32 *noise_table, fixed16_16 noise_wrap,
  u32 buffer_ticks, u32 master_l, u32 master_r)
{
  u32 status = gs->status;
  u32 buffer_index = gbc_sound_buffer_index;
  fixed16_16 sample_index = gs->sample_index;
  fixed16_16 frequency_step = gs->frequency_step;
  fixed16_16 tick_counter = gs->tick_counter;
  fixed16_16 tick_step = gbc_sound_tick_step;
  u32 env = gbc_sound_envelope_volume_table[gs->envelope_volume];
  s32 volume_left  = (s32)(env * master_l);
  s32 volume_right = (s32)(env * master_r);
  u32 rem = buffer_ticks;

  if (status < GBC_SOUND_RIGHT || status > GBC_SOUND_LEFTRIGHT || !rem)
    return;

  while (rem)
  {
    u32 chunk = gbc_chunk_until_tick(rem, tick_counter, tick_step);
    u32 i;
    rem -= chunk;

    if (status == GBC_SOUND_LEFTRIGHT)
    {
      if (volume_left == volume_right)
      {
        for (i = 0; i < chunk; i++)
        {
          u32 idx = sample_index >> 16;
          s32 cur = ((s32)(noise_table[idx >> 5] << (idx & 0x1F)) >> 31) ^ 0x07;
          s32 out = (cur * volume_left + (1 << 17)) >> 18;
          sound_buffer[buffer_index + 1] += out;
          sound_buffer[buffer_index]     += out;
          sample_index += frequency_step;
          if (sample_index >= noise_wrap)
            sample_index -= noise_wrap;
          buffer_index = (buffer_index + 2) & BUFFER_SIZE_MASK;
        }
      }
      else
      {
        for (i = 0; i < chunk; i++)
        {
          u32 idx = sample_index >> 16;
          s32 cur = ((s32)(noise_table[idx >> 5] << (idx & 0x1F)) >> 31) ^ 0x07;
          sound_buffer[buffer_index + 1] += (cur * volume_right + (1 << 17)) >> 18;
          sound_buffer[buffer_index]     += (cur * volume_left  + (1 << 17)) >> 18;
          sample_index += frequency_step;
          if (sample_index >= noise_wrap)
            sample_index -= noise_wrap;
          buffer_index = (buffer_index + 2) & BUFFER_SIZE_MASK;
        }
      }
    }
    else if (status == GBC_SOUND_LEFT)
    {
      for (i = 0; i < chunk; i++)
      {
        u32 idx = sample_index >> 16;
        s32 cur = ((s32)(noise_table[idx >> 5] << (idx & 0x1F)) >> 31) ^ 0x07;
        sound_buffer[buffer_index] += (cur * volume_left + (1 << 17)) >> 18;
        sample_index += frequency_step;
        if (sample_index >= noise_wrap)
          sample_index -= noise_wrap;
        buffer_index = (buffer_index + 2) & BUFFER_SIZE_MASK;
      }
    }
    else if (status == GBC_SOUND_RIGHT)
    {
      for (i = 0; i < chunk; i++)
      {
        u32 idx = sample_index >> 16;
        s32 cur = ((s32)(noise_table[idx >> 5] << (idx & 0x1F)) >> 31) ^ 0x07;
        sound_buffer[buffer_index + 1] += (cur * volume_right + (1 << 17)) >> 18;
        sample_index += frequency_step;
        if (sample_index >= noise_wrap)
          sample_index -= noise_wrap;
        buffer_index = (buffer_index + 2) & BUFFER_SIZE_MASK;
      }
    }

    tick_counter += chunk * tick_step;
    if (tick_counter > 0xFFFFu)
    {
      if (gbc_sound_step_counters(gs, &frequency_step, &volume_left, &volume_right,
                                  master_l, master_r, GBC_CH_ENVELOPE))
        break;
      tick_counter &= 0xFFFFu;
    }
  }

  gs->sample_index = sample_index;
  gs->tick_counter = tick_counter;
}

void render_gbc_sound()
{
  u32 i, i2;
  gbc_sound_struct *gs;
  s32 current_sample;
  u16 sound_status = read_ioreg(REG_SOUNDCNT_X) & 0xFFF0;
  const s8 *sample_data;
  u32 tick_delta = cpu_ticks - gbc_sound_last_cpu_ticks;
  /* tick_delta * sound_frequency / GBC_BASE_RATE, in 16.16 fixed point.
   * Done in 64-bit integer so the result is exact and bit-reproducible
   * across toolchains/arches (the old float form depended on x87 vs SSE
   * rounding and FMA contraction, and lost mantissa bits for large deltas
   * in the overclock build). In the default build this is exactly
   * tick_delta * 256 at 65536 Hz, tick_delta * 128 at 32768 Hz. */
  fixed16_16 buffer_ticks = (fixed16_16)
   ((((u64)tick_delta * sound_frequency) << 16) / GBC_BASE_RATE_INT);
  if (!tick_delta)
    return;

  gbc_update_count++;
  gbc_sound_partial_ticks += fp16_16_fractional_part(buffer_ticks);
  buffer_ticks = fp16_16_to_u32(buffer_ticks);

  if(gbc_sound_partial_ticks > 0xFFFF)
  {
    buffer_ticks += 1;
    gbc_sound_partial_ticks &= 0xFFFF;
  }

  if(sound_on == 1)
  {
    s8 *wave_bank;
    u32 master_scale = gbc_sound_master_volume_table[gbc_sound_master_volume];
    u32 master_l = gbc_sound_channel_volume_table[gbc_sound_master_volume_left] * master_scale;
    u32 master_r = gbc_sound_channel_volume_table[gbc_sound_master_volume_right] * master_scale;

    gs = gbc_sound_channel + 0;
    if(gs->active_flag)
    {
      sound_status |= 0x01;
      sample_data = &square_pattern_duty[gs->sample_table_idx][0];
      gbc_sound_render_table(gs, sample_data, 7u, buffer_ticks,
                             GBC_CH_ENVELOPE | GBC_CH_SWEEP, master_l, master_r);
    }

    gs = gbc_sound_channel + 1;
    if(gs->active_flag)
    {
      sound_status |= 0x02;
      sample_data = &square_pattern_duty[gs->sample_table_idx][0];
      gbc_sound_render_table(gs, sample_data, 7u, buffer_ticks,
                             GBC_CH_ENVELOPE, master_l, master_r);
    }

    gs = gbc_sound_channel + 2;
    if(gbc_sound_wave_update)
    {
       unsigned bank = (gs->wave_bank == 1) ? 1 : 0;
       u8 *wave_ram = ((u8 *)io_registers) + 0x90;

       wave_bank = wave_samples + (bank * 32);
       for(i = 0, i2 = 0; i < 16; i++, i2 += 2)
       {
          current_sample = wave_ram[i];
          wave_bank[i2] = (((current_sample >> 4) & 0x0F) - 8);
          wave_bank[i2 + 1] = ((current_sample & 0x0F) - 8);
       }

       gbc_sound_wave_update = 0;
    }

    if((gs->active_flag) && (gs->master_enable))
    {
      u32 len_mask = 63u;
      sound_status |= 0x04;
      sample_data = wave_samples;
      if(gs->wave_type == 0)
      {
        if(gs->wave_bank == 1)
          sample_data += 32;
        len_mask = 31u;
      }
      gbc_sound_render_table(gs, sample_data, len_mask, buffer_ticks,
                             0u, master_l, master_r);
    }

    gs = gbc_sound_channel + 3;
    if(gs->active_flag)
    {
      sound_status |= 0x08;
      if(gs->noise_type == 1)
        gbc_sound_render_noise_ch(gs, noise_table7, GBC_NOISE_WRAP_HALF,
                                  buffer_ticks, master_l, master_r);
      else
        gbc_sound_render_noise_ch(gs, noise_table15, GBC_NOISE_WRAP_FULL,
                                  buffer_ticks, master_l, master_r);
    }
  }

  write_ioreg(REG_SOUNDCNT_X, sound_status);

  gbc_sound_last_cpu_ticks = cpu_ticks;
  gbc_sound_buffer_index =
   (gbc_sound_buffer_index + (buffer_ticks * 2)) % BUFFER_SIZE;
}
