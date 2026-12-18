extern uint32_t mod_spine_paper(int family, int region, const char *release, uint32_t cover_edge);
extern uint32_t mod_spine_edge_stock(const uint16_t *tiled, int stride, int width, int height);

static const bb_spine_paper_api spine_paper_api = {
 .paper = mod_spine_paper,
 .edge_stock = mod_spine_edge_stock,
};
