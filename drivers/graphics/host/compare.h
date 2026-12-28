/* Single vCPU macOS comparison harness. Never link this into firmware. */
#if !defined(AURORA_CSM_HOST) || !defined(__APPLE__)
#error The Apple GPU comparison backend is for the macOS host only.
#endif
extern int G9AppleDraw(const unsigned *packet, unsigned width, unsigned height,
                       unsigned *pixels, unsigned *depth, const unsigned *image,
                       const unsigned *expected, const unsigned *expected_z);
static int G9Raster(G9Surface *s)
{
    static G9Check ref;
    if (!G9CompareInput(&ref,s)) return 0;
    return G9AppleDraw(s->pending,s->width,s->height,s->pixels,s->planes->depth,
                       s->pending[9]==G9_COPY_RECT ? s->planes->upload : s->planes->texture,
                       ref.frame.pixels,ref.planes.depth);
}
