#include "printer_page.h"
#include "printer_interlace_mask.h"
#include <string.h>
#define SRC_STRIDE (PRINTER_PAGE_SOURCE_PADDED / 8U)
#define SRC_PLANE (PRINTER_PAGE_SOURCE_WIDTH * SRC_STRIDE)
typedef struct { uint8_t *source; uint32_t seen; } load_context_t;
static int load_strip(const uint8_t *planes, uint32_t width, uint32_t y, void *context) {
    load_context_t *load = context;
    if (width != PRINTER_PAGE_SOURCE_WIDTH || y % 192U || y + 192U > PRINTER_PAGE_SOURCE_PADDED ||
        y != load->seen * 192U) return -4;
    for (uint32_t ch = 0; ch < 3; ++ch)
        for (uint32_t x = 0; x < width; ++x)
            memcpy(load->source + ch * SRC_PLANE + x * SRC_STRIDE + y / 8U,
                   planes + ch * width * 24U + x * 24U, 24);
    ++load->seen;
    return 0;
}
static unsigned bit(const uint8_t *p, uint32_t y) { return (p[y / 8U] >> (7U - y % 8U)) & 1U; }
void printer_page_release(printer_page_t *page, void (*release)(void *)) {
    if (!page || !release) return;
    if (page->planes) release(page->planes);
    memset(page, 0, sizeof(*page));
}
int printer_page_prepare(const uint8_t *bin, uint32_t length,
                         const printer_map_config_t *cfg, printer_page_t *page,
                         void *(*allocate)(size_t), void (*release)(void *), void (*yield_cpu)(void)) {
    if (!page || !allocate || !release) return -1;
    memset(page, 0, sizeof(*page));
    printer_map_route_t route;
    uint32_t max_delay = 0;
    for (uint32_t ch = 0; ch < 3; ++ch) for (uint32_t row = 0; row < 192; ++row) {
        if (printer_map_route(ch, row, cfg, &route)) return -1;
        if (route.delay_columns > max_delay) max_delay = route.delay_columns;
    }
    if (max_delay >= PRINTER_PAGE_COLUMNS) return -4;
    uint32_t width = PRINTER_PAGE_COLUMNS - max_delay;
    uint64_t divisor = (uint64_t)PRINTER_PAGE_SOURCE_WIDTH * PRINTER_PAGE_Y_PITCH;
    uint32_t height = (uint32_t)(((uint64_t)width * PRINTER_PAGE_SOURCE_HEIGHT * cfg->x_pitch_centi_um + divisor / 2) / divisor);
    if (!height || height > PRINTER_PAGE_SOURCE_PADDED || width > PRINTER_PAGE_SOURCE_WIDTH) return -4;
    load_context_t load = {allocate(SRC_PLANE * 3U), 0};
    if (!load.source) return -2;
    memset(load.source, 0, SRC_PLANE * 3U);
    printer_map_stats_t stats;
    int result = printer_map_visit_bin(bin, length, cfg, &stats, load_strip, &load, allocate, release, yield_cpu);
    uint16_t *ymap = NULL;
    if (result) goto done;
    if (load.seen != PRINTER_PAGE_SOURCE_PADDED / 192U) { result = -4; goto done; }
    /* Only trim the known native padding, never discard nonzero source data. */
    for (uint32_t ch = 0; ch < 3; ++ch) for (uint32_t x = 0; x < PRINTER_PAGE_SOURCE_WIDTH; ++x) {
        const uint8_t *p = load.source + ch * SRC_PLANE + x * SRC_STRIDE;
        for (uint32_t y = PRINTER_PAGE_SOURCE_HEIGHT; y < PRINTER_PAGE_SOURCE_PADDED; ++y)
            if (bit(p, y)) { result = -4; goto done; }
    }
    page->width = width; page->height = height; page->stride = (height + 7U) / 8U;
    page->swaths = (height + 191U) / 192U; page->max_delay = max_delay; page->cfg = *cfg;
    page->planes = allocate((size_t)width * page->stride * 3U);
    ymap = allocate(PRINTER_PAGE_SOURCE_HEIGHT * sizeof(*ymap));
    if (!page->planes || !ymap) { result = -2; goto done; }
    memset(page->planes, 0, (size_t)width * page->stride * 3U);
    for (uint32_t y = 0; y < PRINTER_PAGE_SOURCE_HEIGHT; ++y)
        ymap[y] = (uint16_t)((uint64_t)y * height / PRINTER_PAGE_SOURCE_HEIGHT);
    /* Forward area union preserves isolated source pixels/lines when reducing.
     * It can darken an already-halftoned photograph; density is not calibrated.
     */
    for (uint32_t ch = 0; ch < 3; ++ch) for (uint32_t x = 0; x < PRINTER_PAGE_SOURCE_WIDTH; ++x) {
        uint32_t dx = x * width / PRINTER_PAGE_SOURCE_WIDTH;
        const uint8_t *source = load.source + ch * SRC_PLANE + x * SRC_STRIDE;
        uint8_t *target = page->planes + ch * width * page->stride + dx * page->stride;
        for (uint32_t y = 0; y < PRINTER_PAGE_SOURCE_HEIGHT; ++y) if (bit(source, y)) {
            ++page->source_dots[ch];
            target[ymap[y] / 8U] |= (uint8_t)(0x80U >> (ymap[y] % 8U));
        }
        if (yield_cpu && (x & 31U) == 0U) yield_cpu();
    }
    for (uint32_t ch = 0; ch < 3; ++ch) for (uint32_t x = 0; x < width; ++x)
        for (uint32_t y = 0; y < height; ++y)
            page->output_dots[ch] += bit(page->planes + ch * width * page->stride + x * page->stride, y);
done:
    if (ymap) release(ymap);
    release(load.source);
    if (result) printer_page_release(page, release);
    return result;
}
static int render_band(const printer_page_t *page, uint32_t first_row, uint32_t rows, unsigned reverse, unsigned interlace,
                        uint8_t *columns, uint32_t column_bytes,
                        uint8_t *scratch, uint32_t scratch_bytes,
                        uint32_t dots[3], void (*yield_cpu)(void)) {
    if (!page || !page->planes || !page->width || !columns || !scratch || !dots || first_row >= page->height || !rows || rows > 192U ||
        column_bytes < PRINTER_PAGE_COLUMNS * 100U || scratch_bytes < page->width * 72U) return -1;
    if (interlace && (192U % rows || first_row % rows || page->cfg.reverse_y)) return -1;
    const uint32_t nozzle_rows = interlace ? 192U : rows;
    printer_map_config_t cfg = page->cfg;
    /* Mode 2 retains the legacy raster but routes on the physical 435/53 grid. */
    const unsigned split = interlace == 2U;
    if (split) {
        if (page->width != 1119U || page->height != 992U || rows != 24U ||
            cfg.x_pitch_centi_um != 3000U || reverse > 1U) return -1;
        cfg.x_pitch_centi_um = 4388U;
    }
    if (reverse) cfg.x_direction = -cfg.x_direction;
    /* Scatter only the requested rows instead of visiting192 rows for every
     * output column. Route validation completes before mutating the output. */
    for (uint32_t ch=0;ch<3;++ch) for (uint32_t row=0;row<nozzle_rows;++row) {
        printer_map_route_t route;
        if (printer_map_route(ch,row,&cfg,&route) || (split ? route.delay_columns > 41U : page->width+route.delay_columns>PRINTER_PAGE_COLUMNS)) return -1;
    }
    memset(columns,0,PRINTER_PAGE_COLUMNS*100U); memset(dots,0,3U*sizeof(*dots));
    uint32_t active_rows = page->height - first_row;
    if (active_rows > nozzle_rows) active_rows = nozzle_rows;
    for (uint32_t ch = 0; ch < 3; ++ch) {
        const uint8_t *plane = page->planes + ch * page->width * page->stride;
        for (uint32_t row = 0; row < active_rows;) {
            const uint32_t y = first_row + row;
            const uint32_t bit_offset = y % 8U;
            uint32_t count = 8U - bit_offset;
            if (count > active_rows - row) count = active_rows - row;
            printer_map_route_t routes[8];
            printer_interlace_choices_t choices[8];
            for (uint32_t i = 0; i < count; ++i) {
                if (printer_map_route(ch, row + i, &cfg, &routes[i])) return -1;
                if (interlace) {
                    const uint32_t source_y = y + i;
                    uint32_t eligible = source_y / rows + 1U;
                    if (eligible > 192U / rows) eligible = 192U / rows;
                    choices[i] = printer_interlace_choices(cfg.first_nozzle + source_y % rows, rows, eligible);
                }
            }
            const unsigned mask = ((1U << count) - 1U) << (8U - bit_offset - count);
            /* Read each packed source byte once and visit only its set pixels. */
            const uint8_t *source = plane + y / 8U;
            for (uint32_t x = 0; x < page->width; ++x, source += page->stride) {
                unsigned pixels = *source & mask;
                uint32_t base_x = reverse ? page->width - 1U - x : x;
                if (split) {
                    /* Round once before mirroring, even at ties. Opposite scans
                     * select complementary half-columns. 160+818+41=1019. */
                    uint32_t half = (x * 1637U + 559U) / 1118U;
                    if (reverse) half = 1637U - half;
                    if (half & 1U) continue;
                    base_x = 160U + half / 2U;
                }
                while (pixels) {
                    const uint32_t i = (uint32_t)__builtin_clz(pixels) - 24U - bit_offset;
                    pixels &= ~(0x80U >> (bit_offset + i));
                    if (interlace && (row + i) / rows != printer_interlace_block(x, y + i, &choices[i])) continue;
                    const printer_map_route_t route = routes[i];
                    columns[(base_x + route.delay_columns) * 100U + route.slot] |= (uint8_t)route.mask;
                    ++dots[ch];
                }
            }
            /* Keep periodic scheduling points without sleeping on every byte. */
            if (yield_cpu && row / 32U != (row + count) / 32U) yield_cpu();
            row += count;
        }
    }
    return 0;
}

int printer_page_render_band(const printer_page_t *page, uint32_t first_row, uint32_t rows,
                        uint8_t *columns, uint32_t column_bytes,
                        uint8_t *scratch, uint32_t scratch_bytes,
                        uint32_t dots[3], void (*yield_cpu)(void)) {
    return render_band(page,first_row,rows,0U,0U,columns,column_bytes,scratch,scratch_bytes,dots,yield_cpu);
}
int printer_page_render_band_reverse(const printer_page_t *page, uint32_t first_row, uint32_t rows,
                        uint8_t *columns, uint32_t column_bytes,
                        uint8_t *scratch, uint32_t scratch_bytes,
                        uint32_t dots[3], void (*yield_cpu)(void)) {
    return render_band(page,first_row,rows,1U,0U,columns,column_bytes,scratch,scratch_bytes,dots,yield_cpu);
}

int printer_page_render_interlaced_band(const printer_page_t *page, uint32_t first_row, uint32_t rows,
                        unsigned reverse, uint8_t *columns, uint32_t column_bytes,
                        uint8_t *scratch, uint32_t scratch_bytes,
                        uint32_t dots[3], void (*yield_cpu)(void)) {
    if (reverse > 1U) return -1;
    return render_band(page,first_row,rows,reverse,1U,columns,column_bytes,scratch,scratch_bytes,dots,yield_cpu);
}

int printer_page_render_split_band(const printer_page_t *page, uint32_t first_row, uint32_t rows,
                        unsigned reverse, uint8_t *columns, uint32_t column_bytes,
                        uint8_t *scratch, uint32_t scratch_bytes,
                        uint32_t dots[3], void (*yield_cpu)(void)) {
    if (reverse > 1U) return -1;
    return render_band(page,first_row,rows,reverse,2U,columns,column_bytes,scratch,scratch_bytes,dots,yield_cpu);
}

int printer_page_render(const printer_page_t *page, uint32_t swath,
                        uint8_t *columns, uint32_t column_bytes,
                        uint8_t *scratch, uint32_t scratch_bytes,
                        uint32_t dots[3], void (*yield_cpu)(void)) {
    if (!page || swath >= page->swaths) return -1;
    return printer_page_render_band(page, swath * 192U, 192U, columns, column_bytes,
                                    scratch, scratch_bytes, dots, yield_cpu);
}

int printer_page_transform(printer_page_t *page, uint32_t flags, void (*yield_cpu)(void)) {
    if (!page || !page->planes || (flags & ~3U)) return -1;
    if (flags & 1U) for (uint32_t ch = 0; ch < 3; ++ch)
        for (uint32_t x = 0; x < page->width / 2U; ++x) {
            uint8_t *a = page->planes + ch * page->width * page->stride + x * page->stride;
            uint8_t *b = page->planes + ch * page->width * page->stride + (page->width - 1U - x) * page->stride;
            for (uint32_t i = 0; i < page->stride; ++i) { uint8_t value = a[i]; a[i] = b[i]; b[i] = value; }
            if (yield_cpu && (x & 31U) == 0U) yield_cpu();
        }
    if (flags & 2U) for (uint32_t ch = 0; ch < 3; ++ch)
        for (uint32_t x = 0; x < page->width; ++x) {
            uint8_t *p = page->planes + ch * page->width * page->stride + x * page->stride;
            for (uint32_t y = 0; y < page->height / 2U; ++y) {
                uint32_t other = page->height - 1U - y;
                if (bit(p, y) != bit(p, other)) {
                    p[y / 8U] ^= (uint8_t)(0x80U >> (y % 8U));
                    p[other / 8U] ^= (uint8_t)(0x80U >> (other % 8U));
                }
            }
            if (yield_cpu && (x & 31U) == 0U) yield_cpu();
        }
    return 0;
}

int printer_page_color_columns(const uint8_t *source, uint8_t *target,
                               uint32_t bytes, uint32_t channel_mask) {
    if (!source || !target || source == target || !bytes || !channel_mask || (channel_mask & ~7U)) return -1;
    uintptr_t a = (uintptr_t)source, b = (uintptr_t)target;
    if (a < b ? b - a < bytes : a - b < bytes) return -1;
    uint8_t domains = 0;
    for (unsigned ch = 0; ch < 3; ++ch) if (channel_mask & (1U << ch)) domains |= (uint8_t)(3U << (2U * ch));
    for (uint32_t i = 0; i < bytes; ++i) if (source[i] & 0xC0U) return -1;
    for (uint32_t i = 0; i < bytes; ++i) target[i] = source[i] & domains;
    return 0;
}

/* One pass over packed 8x8 tiles. Use original bits for all decisions.
 * The weakest plane controls the gain so a saturated single colour or
 * light background cannot turn into a dark patch. */
void printer_page_dark25(printer_page_t *p, void (*yield_cpu)(void))
{
    const uint32_t plane = p->width * p->stride;
    for (uint32_t x = 0; x < p->width; x += 8U) {
        const unsigned w = p->width - x < 8U ? p->width - x : 8U;
        for (uint32_t y = 0; y < p->height; y += 8U) {
            const unsigned h = p->height - y < 8U ? p->height - y : 8U;
            const unsigned area = w * h;
            if (area < 16U) continue;
            uint8_t cols[3][8] = {{0}};
            unsigned count[3] = {0}, weakest = area;
            uint8_t *base = p->planes + x * p->stride + y / 8U;
            for (unsigned c = 0; c < 3; ++c) {
                for (unsigned i = 0; i < w; ++i) {
                    uint8_t b = base[c * plane + i * p->stride];
                    cols[c][i] = b & (0xffU << (8U - h));
                    count[c] += __builtin_popcount((unsigned)cols[c][i]);
                }
                if (count[c] < weakest) weakest = count[c];
            }
            if (3U * weakest <= area || weakest == area) continue;
            /* Ramp from zero at 1/3 to +25% at 1/2. Leave at least half
             * the remaining holes to preserve shadow detail. */
            unsigned ramp = 6U * weakest - 2U * area;
            if (ramp > area) ramp = area;
            uint32_t seed = (x / 8U + 1U) * 2654435761U ^ (y / 8U + 1U) * 2246822519U;
            seed ^= seed >> 16;
            for (unsigned c = 0; c < 3; ++c) {
                unsigned quota = (count[c] * ramp) / (4U * area);
                if (quota > (area - count[c]) / 2U) quota = (area - count[c]) / 2U;
                /* Same deterministic shuffle on identical planes keeps
                 * neutral pixels neutral. Fill only gaps between ink dots. */
                uint8_t order[64];
                if (!quota) continue;
                for (unsigned n = 0; n < 64; ++n) order[n] = (uint8_t)n;
                uint32_t state = seed;
                for (unsigned n = 64; n && quota; --n) {
                    state = state * 1664525U + 1013904223U;
                    unsigned j = ((state >> 16) * n) >> 16;
                    unsigned pos = order[j], i = pos >> 3, row = pos & 7U;
                    order[j] = order[n - 1U];
                    unsigned mask = 0x80U >> row;
                    if (i >= w || row >= h || (cols[c][i] & mask)) continue;
                    unsigned b = cols[c][i];
                    if (!((b << 1) & (b >> 1) & mask) &&
                        !(i && i + 1U < w && (cols[c][i-1] & cols[c][i+1] & mask))) continue;
                    base[c * plane + i * p->stride] |= mask;
                    ++p->output_dots[c];
                    --quota;
                }
            }
        }
        if (yield_cpu && (x & 31U) == 0U) yield_cpu();
    }
}

/* Check CMY counts independently of the split renderer. A row is final
 * once the sweep pair whose origin contains it has completed. */
int page_rows_begin(page_rows_t *a, const printer_page_t *p, void (*yield_cpu)(void))
{
    if (!a || !p || !p->planes || p->height!=992U || p->width!=1119U || p->stride!=124U) return -1;
    memset(a,0,sizeof(*a));
    memset(a->row,255,sizeof(a->row));
    printer_map_config_t cfg=p->cfg;
    cfg.x_pitch_centi_um=4388U;
    for (unsigned c=0;c<3;++c) {
        for (unsigned r=0;r<192;++r) {
            printer_map_route_t rt;
            if (printer_map_route(c,r,&cfg,&rt) || rt.slot>=100U || !rt.mask || rt.mask>32U) return -1;
            unsigned bit=__builtin_ctz(rt.mask);
            if (bit/2!=c || a->row[rt.slot][bit]!=255) return -1;
            a->row[rt.slot][bit]=(uint8_t)r;
        }
        for (unsigned x=0;x<p->width;++x) {
            const uint8_t *src=p->planes+(c*p->width+x)*p->stride;
            for (unsigned b=0;b<p->stride;++b) {
                unsigned bits=src[b];
                while (bits) {
                    unsigned j=__builtin_clz(bits)-24U;
                    ++a->remaining[b*8+j][c];
                    bits&=~(128U>>j);
                }
            }
            if (yield_cpu && (x&255U)==255U) yield_cpu();
        }
    }
    return 0;
}

int page_rows_count(page_rows_t *a, unsigned origin, const uint8_t *columns)
{
    if (!a || !columns || origin>=992U || origin%24U) return -1;
    for (unsigned x=0;x<PRINTER_PAGE_COLUMNS;++x) {
        for (unsigned slot=0;slot<100;++slot) {
            unsigned bits=*columns++;
            while (bits) {
                unsigned bit=__builtin_ctz(bits);
                if (bit>=6 || a->row[slot][bit]>=192U) return -1;
                unsigned y=origin+a->row[slot][bit];
                if (y>=992U) return -1;
                if (--a->remaining[y][bit/2]<0) return -1;
                bits&=bits-1U;
            }
        }
    }
    return 0;
}

/* Among the 1638 nominal half-columns, only use gaps flanked by two
 * composite black pixels. Select one candidate in each complete group
 * of two per row, with a changing phase to avoid fixed stripes. */
static unsigned split_grid(unsigned x){return (x*1637U+559U)/1118U;}
static unsigned composite(const printer_page_t *p,unsigned x,unsigned y){
    unsigned stride=p->width*p->stride;
    const uint8_t *v=p->planes+x*p->stride+y/8;
    return v[0]&v[stride]&v[2*stride]&(128U>>(y%8));
}
unsigned gap11_plan(const printer_page_t *p,page_rows_t *a,gap11_t *g,void (*yield_cpu)(void)){
    memset(g,0,sizeof(*g));
    unsigned total=0;
    for(unsigned y=0;y<992;++y){
        unsigned candidates[2],n=0;
        uint32_t state=0x9372bdefU ^ ((y+1U)*0x9e3779b1U);
        for(unsigned x=0;x<1118;++x){
            unsigned q=split_grid(x);
            if(split_grid(x+1)!=q+2 || !composite(p,x,y) || !composite(p,x+1,y))continue;
            candidates[n++]=q-x;
            if(n!=2)continue;
            state=state*1664525U+1013904223U;
            unsigned gap=candidates[(state>>31)];
            g->bits[gap][y/8]|=128U>>(y%8);
            for(unsigned c=0;c<3;++c)++a->remaining[y][c];
            ++total;
            n=0;
        }
        if(yield_cpu && y%128==127)yield_cpu();
    }
    return total;
}

int gap11_apply(const printer_page_t *p,const gap11_t *g,unsigned origin,unsigned reverse,
                uint8_t *columns,uint32_t dots[3]){
    if(origin>=992 || origin%24 || reverse>1)return -1;
    printer_map_config_t cfg=p->cfg;
    cfg.x_pitch_centi_um=4388;
    if(reverse)cfg.x_direction=-cfg.x_direction;
    for(unsigned r=0;r<192 && origin+r<992;++r){
        unsigned y=origin+r, eligible=y/24+1;
        printer_interlace_choices_t choices=printer_interlace_choices(cfg.first_nozzle+y%24,24,eligible<8?eligible:8);
        printer_map_route_t rt[3];
        for(unsigned c=0;c<3;++c)
            if(printer_map_route(c,r,&cfg,&rt[c]) || rt[c].slot>=100 || rt[c].delay_columns>41)return -1;
        for(unsigned x=0;x<1118;++x){
            unsigned q=split_grid(x);
            if(split_grid(x+1)!=q+2 || !(g->bits[q-x][y/8]&(128U>>(y%8))))continue;
            unsigned half=reverse?1637-(q+1):q+1;
            if((half&1U) || printer_interlace_block(q+1,y,&choices)!=r/24)continue;
            for(unsigned c=0;c<3;++c){
                uint8_t *v=columns+(160+half/2+rt[c].delay_columns)*100+rt[c].slot;
                if(*v&rt[c].mask)return -1;
                *v|=rt[c].mask;
                ++dots[c];
            }
        }
    }
    return 0;
}

/* Remove a small neutral component in clearly chromatic 8x8 tiles.
 * Touch only CMY triples, always remove the same three bits together. */
unsigned page_color12(printer_page_t *p,void (*yield_cpu)(void)){
    if(!p || !p->planes || p->width!=1119 || p->height!=992 || p->stride!=124)return 0;
    const unsigned plane=p->width*p->stride;
    unsigned removed=0;
    for(unsigned x=0;x<p->width;x+=8){
        unsigned w=p->width-x<8?p->width-x:8;
        for(unsigned b=0;b<p->stride;++b){
            unsigned count[3]={0},n=0;
            uint8_t positions[64];
            uint8_t *v=p->planes+x*p->stride+b;
            for(unsigned i=0;i<w;++i){
                unsigned all=255;
                for(unsigned c=0;c<3;++c){
                    unsigned bits=v[i*p->stride+c*plane];
                    count[c]+=__builtin_popcount(bits);
                    all&=bits;
                }
                while(all){
                    positions[n++]=(uint8_t)(8*i+__builtin_ctz(all));
                    all&=all-1;
                }
            }
            unsigned lo=count[0],hi=lo;
            for(unsigned c=1;c<3;++c){
                if(count[c]<lo)lo=count[c];
                if(count[c]>hi)hi=count[c];
            }
            if(hi<4*w || hi-lo<2*w || lo>4*w)continue;
            unsigned quota=n/5;
            uint32_t seed=x*0x9e3779b1U+b*0x85ebca77U;
            while(quota){
                seed=1664525U*seed+1013904223U;
                unsigned j=((seed>>16)*n)>>16, pos=positions[j];
                positions[j]=positions[--n];
                for(unsigned c=0;c<3;++c)
                    v[(pos/8)*p->stride+c*plane]&=(uint8_t)~(1U<<(pos%8));
                ++removed;
                --quota;
            }
        }
        if(yield_cpu && x%128==0)yield_cpu();
    }
    for(unsigned c=0;c<3;++c)p->output_dots[c]-=removed;
    return removed;
}
