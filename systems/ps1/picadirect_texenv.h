#ifndef BREADBOX_PICADIRECT_TEXENV_H
#define BREADBOX_PICADIRECT_TEXENV_H

// citro3d marks the six texture environment stages in bits 26..31.
static inline u32 texenv_dirty(u32 flags)
{
	return (flags & C3DiF_TexEnvAll) >> 26;
}

// Clear the lowest dirty bit so the draw keeps citro3d's stage order.
static inline unsigned texenv_next(u32 *dirty)
{
	unsigned stage = __builtin_ctz(*dirty);
	*dirty ^= BIT(stage);
	return stage;
}

#endif
