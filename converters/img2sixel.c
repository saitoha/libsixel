/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2021-2025 libsixel developers. See `AUTHORS`.
 * Copyright (c) 2014-2018 Hayaki Saito
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of
 * this software and associated documentation files (the "Software"), to deal in
 * the Software without restriction, including without limitation the rights to
 * use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
 * the Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
 * FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
 * COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
 * IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

#if !defined(_POSIX_C_SOURCE)
# define _POSIX_C_SOURCE 200809L
#endif

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <limits.h>

#if HAVE_ERRNO_H
# include <errno.h>
#endif
#if HAVE_UNISTD_H
# include <unistd.h>
#elif HAVE_SYS_UNISTD_H
# include <sys/unistd.h>
#endif
#if HAVE_CTYPE_H
# include <ctype.h>
#endif
#if HAVE_SYS_TYPES_H
#include <sys/types.h>
#endif
#if HAVE_GETOPT_H
# include <getopt.h>
#endif
#if HAVE_INTTYPES_H
# include <inttypes.h>
#endif
#if HAVE_TIME_H
# include <time.h>
#endif
#if HAVE_SIGNAL_H
# include <signal.h>
#elif HAVE_SYS_SIGNAL_H
# include <sys/signal.h>
#endif

/* Keep SIZE_MAX available even on strict C99 environments. */
#ifndef SIZE_MAX
# define SIZE_MAX ((size_t)-1)
#endif

#include <sixel.h>
#include "malloc_stub.h"
#include "getopt_stub.h"
#include "completion_utils.h"
#include "terminal-color-job.h"
#include "aborttrace.h"
#include "cli.h"

/* for msvc */
#ifndef STDIN_FILENO
# define STDIN_FILENO 0
#endif
#ifndef STDOUT_FILENO
# define STDOUT_FILENO 1
#endif
#ifndef STDERR_FILENO
# define STDERR_FILENO 2
#endif

const char *img2sixel_compat_getenv(const char *name);
int img2sixel_compat_setenv(const char *name, const char *value);
int img2sixel_trace_topic_is_enabled(char const *topic);
void img2sixel_trace_topic_message(const char *topic, const char *format, ...);
SIXEL_INTERNAL_API void
sixel_encoder_defer_sixel_outfile(sixel_encoder_t *, int, char *const *);
SIXEL_INTERNAL_API int sixel_diagnostics_mode_is_code(void);
SIXEL_INTERNAL_API int sixel_diagnostics_quiet_is_enabled(void);
SIXEL_INTERNAL_API int
sixel_option_encoder_environment_is_present(int optflag);
SIXEL_INTERNAL_API int
sixel_option_loader_osc11_query_environment_is_present(void);

#if !defined(LIBSIXEL_OPTIONS_H)
/*
 * Keep the converter loosely coupled from private src/ headers while still
 * reusing the shared option-matching implementation from libsixel.
 */
typedef struct sixel_option_choice {
    char const *name;
    int value;
} sixel_option_choice_t;

typedef enum sixel_option_choice_result {
    SIXEL_OPTION_CHOICE_MATCH = 0,
    SIXEL_OPTION_CHOICE_AMBIGUOUS = 1,
    SIXEL_OPTION_CHOICE_NONE = 2
} sixel_option_choice_result_t;

sixel_option_choice_result_t
sixel_option_match_choice(
    char const *value,
    sixel_option_choice_t const *choices,
    size_t choice_count,
    int *matched_value,
    char *diagnostic,
    size_t diagnostic_size);

void
sixel_option_report_ambiguous_prefix(
    char const *value,
    char const *candidates,
    char *buffer,
    size_t buffer_size);

void
sixel_option_report_invalid_choice(
    char const *base_message,
    char const *suggestions,
    char *buffer,
    size_t buffer_size);
#endif /* !defined(LIBSIXEL_OPTIONS_H) */

/*
 * Option-specific help snippets drive both the --help output and
 * contextual error reporting.  The layout below mirrors a table:
 *
 *   +-----------+-------------+-----------------------------+
 *   | short opt | long option | contextual help text        |
 *   +-----------+-------------+-----------------------------+
 *
 * When the user supplies an invalid argument we weave the table entry
 * into the diagnostic so they see the relevant manual section without
 * hunting for "img2sixel -H".  The diagram above acts as a quick cheat
 * sheet for the structure we maintain.
 */
/*
 * The quantize-model section is long enough that adjacent literals exceed
 * the C99 minimum translation limit for string literal length.
 * Keep this warning suppression local to the help table.
 */
#if defined(__clang__)
# pragma clang diagnostic push
# pragma clang diagnostic ignored "-Woverlength-strings"
#elif defined(__GNUC__) && !defined(__PCC__)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Woverlength-strings"
#endif
static cli_option_help_t const g_option_help_table[] = {
    {
        'o',
        "outfile",
        "-o, --outfile\n"
        "    specify output file name. (default:stdout) Use a name ending "
        "in \".png\" or the literal\n"
        "    \"png:-\" or prefix a path with \"png:\" to emit PNG data "
        "recreated from the SIXEL\n"
        "    pipeline. For ordinary palette SIXEL, the PNG keeps the "
        "palette indices and matches\n"
        "    the quantized and dithered output. High-color output is not "
        "an indexed-exact\n"
        "    snapshot because it redefines palette registers while "
        "painting. \"png:-\" writes to\n"
        "    stdout while \"png:<path>\" saves the PNG next to the SIXEL "
        "output. Supplying\n"
        "    \"-o output.png\" writes the PNG directly to that path.\n"
        "    PNG snapshots conflict with -Z delta; select -Z full first.\n"
    },
    {
        '=',
        "threading-policy",
        "-= POLICY[:KEY=VALUE...], --threading-policy=POLICY[:KEY=VALUE...]\n"
        "    choose how the thread budget is spent:\n"
        "      lazy     -> independent branches and pipelines only\n"
        "      balanced -> size heuristics; cap to performance CPUs (default)\n"
        "      greedy   -> fan out; ignore -j minimum-size thresholds\n"
        "    global_budget=COUNT|all (B) sets the total budget.\n"
        "    Default: all hardware threads, capped to performance CPUs.\n"
        "    Lazy defaults to one dither band; explicit dither wins.\n"
        "    With palette=frame, frame keys and prepare_workers preserve\n"
        "    output; dither workers select the parallel band split. Stage\n"
        "    limits that exceed the budget shrink to fit it.\n"
        "    decode=COUNT (S) caps builtin SIXEL input parsing.\n"
        "    Each encoder owns its policy independently.\n"
        "    frame concurrency:\n"
        "      load=serial|ahead    -> decode frames ahead of encoding\n"
        "                              (default ahead; short Lahead)\n"
        "      load_depth=1..16     -> frames decoded ahead (default 4; Q)\n"
        "      prepare=serial|ahead -> prepare frame n+1 while frame n is\n"
        "                              emitted (default ahead; P)\n"
        "      palette=frame|latest|auto -> palette source of each frame\n"
        "      auto compares measured frame intervals (default: frame)\n"
        "                              (default frame; latest reuses\n"
        "                              completed CPU animation palettes; C)\n"
        "    Latest selects the newest published palette with sequence <= n,\n"
        "    once after delay and before LUT/gradient setup. The first frame\n"
        "    waits for its own palette. Output depends on completion timing.\n"
        "    Serial execution, still/fixed/indexed/high-color, GPU-enabled,\n"
        "    DRCS, presentation/repair and macro paths keep frame behavior.\n"
        "    Latest shares the budget between palette, preparation and\n"
        "    application/encode work; it does not promise a speedup.\n"
        "    Latest supports delta and palette export; incompatible\n"
        "    alpha/color profiles wait for the current frame palette.\n"
        "    per-stage limits:\n"
        "      dither=COUNT         -> palette application workers (D)\n"
        "      encode=COUNT         -> SIXEL encode workers (E)\n"
        "      prepare_workers=COUNT -> scale, colorspace, sampling and\n"
        "                              palette workers (W)\n"
        "      pin=0|1              -> bind workers to CPUs (I)\n"
        "    compact suboption names (uppercase letter + value):\n"
        "      global_budget=B, load=L, load_depth=Q, prepare=P,\n"
        "      palette=C, dither=D,\n"
        "      encode=E, prepare_workers=W, decode=S, pin=I\n"
        "    img2sixel defaults to 'balanced' when\n"
        "    SIXEL_ENCODER_THREADING_POLICY is unset or empty.\n"
    },
    {
        '.',
        "precision-policy",
        "-. POLICY, --precision-policy=POLICY\n"
        "    select the sample precision of palette application.\n"
        "      auto    -> promote to float32 where processing requires it.\n"
        "      8bit    -> apply the palette on 8-bit gamma samples; earlier\n"
        "                 stages may use float32. Rejects a non-sRGB -W\n"
        "                 and a named -U destination.\n"
        "      float32 -> request float even when bytes would suffice.\n"
    },
    {
        '7',
        "7bit-mode",
        "-7, --7bit-mode\n"
        "    generate a sixel image for 7bit terminals or printers (default)\n"
    },
    {
        '8',
        "8bit-mode",
        "-8, --8bit-mode\n"
        "    generate a sixel image for 8bit terminals or printers\n"
    },
    {
        'R',
        "gri-limit",
        "-R, --gri-limit\n"
        "    limit arguments of DECGRI('!') to 255\n"
    },
    {
        'p',
        "colors",
        "-p COLORS, --colors=COLORS\n"
        "    specify number of colors to reduce the image to (default=256)\n"
    },
    {
        'Q',
        "quantize-model",
        "-Q MODEL, --quantize-model=MODEL\n"
        "    choose the palette solver.\n"
        "      long suboptions use key=value; uppercase short forms use "
        "Kvalue.\n"
        "      every model accepts :sample_target=COUNT (:CCOUNT), which\n"
        "      overrides automatic palette sampling with a positive count.\n"
        "      auto     -> choose quantize model automatically (default) auto maps to the heckbert\n"
        "      heckbert -> traditional Heckbert median-cut implementation. auto/heckbert\n"
        "      sub-option:\n"
        "        :profile=NAME (:PNAME) compat, speed, quality\n"
        "      kmeans   -> k-means clustering. sub-option:\n"
        "          :backend=NAME (:GNAME) cpu (default), gpu or auto.\n"
        "              gpu uses Metal FP32 Lloyd iteration when supported;\n"
        "              requires -Gauto (CPU fallback) or -Gforce (error).\n"
        "              Feedback and iteration snap are CPU-only.\n"
        "              GPU scans all centers; prune controls CPU execution.\n"
        "          :inittype=TYPE (:ITYPE) choose k-means seed mode:\n"
        "              auto -> choose seed mode automatically (default)\n"
        "              none -> disable specialized seeding\n"
        "              pca  -> choose seeds from PCA axis\n"
        "          :threshold=VALUE (:TVALUE) stop refinement when delta "
        "reaches VALUE (0.0-0.5).\n"
        "          :binbits=BITS (:NBITS) histogram bits per channel "
        "(4-8, default 6).\n"
        "          :mapping=SPACE (:MSPACE) histogram mapping space:\n"
        "              uniform -> use linear RGB cube mapping\n"
        "              srgb    -> use sRGB gamma-aware mapping\n"
        "          :softdist=KIND (:DKIND) soft binning kernel:\n"
        "              trilinear -> trilinear kernel\n"
        "          :feedback=0|1 (:F0 or :F1) residual histogram feedback;\n"
        "              0 disables feedback (default), 1 enables it.\n"
        "          :prune=POLICY k-means pruning policy:\n"
        "              auto    -> choose Hamerly pruning (default)\n"
        "              none    -> disable pruning\n"
        "              hamerly -> use upper/lower-bound pruning\n"
        "              elkan   -> use per-center bound pruning\n"
        "              yinyang -> use grouped bound pruning\n"
        "          :seed=VALUE (:SVALUE) uint32 random seed (0-4294967295).\n"
        "          :restarts=COUNT restart count (1-32, default 1).\n"
        "          :iter=COUNT Lloyd iteration cap (1-100). takes precedence over\n"
        "            :iter_max when both are specified.\n"
        "          :iter_max=COUNT Lloyd iteration cap (1-100, default 20).\n"
        "          :miniter=COUNT minimum iteration floor (0 or 1-100).\n"
        "          :polish_iter=COUNT extra post-iteration refinement count (0 or 1-16).\n"
        "          :feedback_slots=COUNT relocate this many weak clusters per feedback step (1-16,\n"
        "          default 1).\n"
        "          :feedback_interval=COUNT run feedback every N iterations (1-64, default 1).\n"
        "      compact suboption names (uppercase letter + value):\n"
        "        all models: sample_target=C\n"
        "        heckbert: profile=P, cut=median|sse (T),\n"
        "          order=population|sse (O), weights=auto|L/A/B (W)\n"
        "        kmeans: backend=G, inittype=I, threshold=T, binbits=N, mapping=M,\n"
        "          softdist=D, feedback=F,\n"
        "          prune=P, seed=S, restarts=E, iter=A, iter_max=X,\n"
        "          miniter=U, polish_iter=H, feedback_slots=K,\n"
        "          feedback_interval=J\n"
        "        medoids: algo=A, seed=S, iter=I, sample=M,\n"
        "          clara_trials=T, clara_sample=K, clarans_local=J,\n"
        "          clarans_neighbors=N, bandit_iter=D,\n"
        "          bandit_candidates=E, bandit_batch=X, histbits=H,\n"
        "          point_budget=B, rare_keep=R, prune_mass=U, auction=Q,\n"
        "          auction_shortlist=Y\n"
        "        center: algo=A, profile=P, seed=S, auto_policy=Q,\n"
        "          auto_fft_threshold=F, space_policy=E,\n"
        "          candidate_policy=Z, restarts=X, init_seeds=N, iter=I,\n"
        "          histbits=H, point_budget=B, rare_keep=R, prune_mass=U,\n"
        "          budget_policy=D, budget_scale=Y, swap_topk=K,\n"
        "          swap_update=M, swap_patience=T, swap_min_gain=J\n"
        "      medoids -> k-medoids clustering. sub-option:\n"
        "          :algo=NAME (:ANAME) choose k-medoids solver:\n"
        "              auto      -> adaptive default (small PAM, mid CLARA, large BanditPAM)\n"
        "              pam       -> exhaustive swap search\n"
        "              sample    -> CLARA:\n"
        "                           PAM on subsamples\n"
        "              random    -> CLARANS:\n"
        "                           randomized neighbor search\n"
        "              bandit    -> BanditPAM:\n"
        "                           bandit swap pruning\n"
        "          :seed=VALUE (:SVALUE) uint32 random seed "
        "(0-4294967295, default 1).\n"
        "          :iter=COUNT PAM iteration cap (1-64).\n"
        "          :sample=COUNT candidate cap hint (0 or 64-1048576).\n"
        "          :point_budget=COUNT candidate cap (64-16384). with :sample uses min(sample,\n"
        "          point_budget).\n"
        "          :histbits=BITS histogram bits/channel (3-6).\n"
        "          :rare_keep=COUNT keep low-frequency bins (0-1024).\n"
        "          :prune_mass=RATIO retain cumulative mass (0.900-1.000).\n"
        "          :auction=0|1 enable capacity-aware auction\n"
        "          reassignment (default 0).\n"
        "          :auction_shortlist=COUNT auction shortlist width\n"
        "          (2-8, default 4).\n"
        "          :clara_trials=COUNT CLARA trial count (1-32).\n"
        "          :clara_sample=COUNT CLARA sample size (0 or 64-1048576).\n"
        "          :clarans_local=COUNT CLARANS local searches (1-32).\n"
        "          :clarans_neighbors=COUNT CLARANS neighbor budget (0 or 1-5000000).\n"
        "          :bandit_iter=COUNT BanditPAM iteration cap (1-64).\n"
        "          :bandit_candidates=COUNT Bandit candidate budget (8-4096).\n"
        "          :bandit_batch=COUNT Bandit mini-batch size (8-4096).\n"
        "      center  -> discrete k-center clustering. sub-option:\n"
        "          :algo=NAME (:ANAME) choose center solver:\n"
        "              auto   -> choose fft/hybrid from quality and sample budget\n"
        "              fft    -> Gonzalez farthest-first traversal\n"
        "              swap   -> local swap refinement from random seeds\n"
        "              hybrid -> fft initialization + swap refinement\n"
        "          :profile=NAME choose center preset:\n"
        "              legacy  -> compatibility defaults\n"
        "              speed   -> faster adaptive preset\n"
        "              balance -> balanced adaptive preset\n"
        "              quality -> quality-first adaptive preset\n"
        "          :auto_policy=NAME choose auto algo policy:\n"
        "              legacy -> historical quality/point-count split\n"
        "              adaptive -> threshold-based adaptive split\n"
        "          :auto_fft_threshold=COUNT adaptive auto threshold (256-65536,\n"
        "          default 2048).\n"
        "          :space_policy=NAME choose color-space policy for adaptive auto:\n"
        "              legacy -> neutral split\n"
        "              perceptual -> bias to hybrid in perceptual spaces\n"
        "          :candidate_policy=NAME choose candidate collector:\n"
        "              legacy -> frequency-ranked histogram bins\n"
        "              hybrid -> frequency + dispersion + rare bins\n"
        "          :seed=VALUE (:SVALUE) uint32 random seed "
        "(0-4294967295, default 1).\n"
        "          :restarts=COUNT restart count (1-32, default 1).\n"
        "          :init_seeds=COUNT initial-center trial count (1-8, default 1).\n"
        "          :iter=COUNT swap iteration cap (1-64, default 16).\n"
        "          :histbits=BITS histogram bits/channel (3-6, default 5).\n"
        "          :point_budget=COUNT candidate cap (0 or 64-16384, default 0=auto).\n"
        "          :rare_keep=COUNT preserve rare bins after mass pruning\n"
        "          (0 or 1-2048, default 0).\n"
        "          :prune_mass=RATIO retain cumulative mass (0.900-1.000,\n"
        "          default 0.995).\n"
        "          :budget_policy=NAME choose auto point-budget policy:\n"
        "              legacy -> historical reqcolors scaling\n"
        "              adaptive -> visible/active-count adaptive scaling\n"
        "          :budget_scale=VALUE budget multiplier (0.25-4.00,\n"
        "          default 1.0).\n"
        "          :swap_topk=COUNT evaluate top-k farthest candidates per\n"
        "          swap iteration (1-16, default 1).\n"
        "          :swap_update=NAME choose swap update path:\n"
        "              full -> full assignment recomputation\n"
        "              incremental -> nearest/second-nearest cache reuse\n"
        "          :swap_patience=COUNT stop after this many non-improving\n"
        "          swap iterations (0 or 1-8, default 0).\n"
        "          :swap_min_gain=VALUE minimum radius gain per accepted swap\n"
        "          (0.0-8.0, default 0.0).\n"
    },
    {
        '4',
        "sampling-policy",
        "-4 POLICY, --sampling-policy=POLICY\n"
        "    choose which pixels feed palette construction:\n"
        "      auto          -> use adaptive-grid at every thread count.\n"
        "      full-frame    -> use the preprocessed output frame.\n"
        "      adaptive-grid -> sample the loaded frame before preprocessing.\n"
        "    Thread availability may overlap adaptive sampling with other "
        "work,\n"
        "    but does not select the sampling policy.\n"
        "    suboption: solid=S accepts on or off (default on). off\n"
        "    skips the solid-region scan: faster, but thin features may enter\n"
        "    the palette only when the grid lands on them.\n"
    },
    {
        '5',
        "binning-policy",
        "-5 POLICY, --binning-policy=POLICY\n"
        "    choose how sampled colors become weighted quantizer input:\n"
        "      auto  -> use hard when supported; otherwise use a compatible "
        "form.\n"
        "      none  -> pass every sampled color through unchanged.\n"
        "      exact -> combine only identical colors at full precision.\n"
        "      hard  -> assign each color to one finite grid bin.\n"
        "      soft  -> distribute color mass with trilinear weights.\n"
        "    Explicit exact, hard, or soft selects k-means when -Q is auto.\n"
        "    auto suboption: strength=S (0..100, default 100).\n"
        "    Zero keeps the nominal grid; 100 spends all spare addresses.\n"
    },
    {
        'F',
        "merge-policy",
        "-F POLICY, --merge-policy=POLICY\n"
        "    choose final palette merge independently of the quantizer:\n"
        "      auto -> choose automatically (default)\n"
        "      none -> skip the final merge\n"
        "      ward -> use Ward-distance merging\n"
        "    sub-option:\n"
        "      :merge_oversplit=FACTOR (:OFACTOR), 1.0-3.0\n"
        "      :merge_lloyd=COUNT (:LCOUNT), 0-30\n"
        "      :channel_l=FACTOR (:CFACTOR), 0.0-1.0\n"
        "    Environments: SIXEL_PALETTE_FINAL_MERGE,\n"
        "    SIXEL_PALETTE_OVERSPLIT_FACTOR,\n"
        "    SIXEL_PALETTE_FINAL_MERGE_ADDITIONAL_LLOYD_ITER_COUNT, and\n"
        "    SIXEL_PALETTE_MERGE_CHANNEL_FACTOR_L.\n"
    },
    {
        'a',
        "cover-policy",
        "-a POLICY, --cover-policy=POLICY\n"
        "    anchor the palette after any quantizer. POLICY is one of:\n"
        "      auto, off, corners, faces, edges, all\n"
        "    Each set contains the previous one. Auto is off for\n"
        "    float palettes; byte palettes select by palette size.\n"
        "    Mode/growth alone do not enable float auto repair.\n"
        "    sub-option:\n"
        "      :cover_grow=0|1 (:V0 or :V1)\n"
        "      :cover_mode=soft|hard (:Wsoft or :Whard)\n"
        "    SIXEL_PALETTE_COVER and SIXEL_PALETTE_COVER_*\n"
        "    environments provide defaults.\n"
    },
    {
        '0',
        "clamp-policy",
        "-0 POLICY, --clamp-policy=POLICY\n"
        "    control byte/float spatial dither feedback: auto, soft, hard, none.\n"
        "    Default auto selects soft; colorspace\n"
        "    conversion is unaffected; no policy promotes to float.\n"
        "    :threshold=VALUE (:TVALUE), 1.0-16.0, soft headroom boundary.\n"
        "    Default threshold: 1.01.\n"
        "    SIXEL_DITHER_CLAMP_POLICY and SIXEL_DITHER_CLAMP_THRESHOLD\n"
        "    provide environment defaults.\n"
    },
    {
        '_',
        "snap-policy",
        "-_ POLICY, --snap-policy=POLICY\n"
        "    control whether and how palette channels approach the 101\n"
        "    reversible SIXEL tone levels. POLICY is one of:\n"
        "      none, auto, nearest, reversible\n"
        "    Default: none. auto selects nearest; timing defaults to once.\n"
        "    sub-option:\n"
        "      :timing=once|polish|merge|resolve|all (:Ivalue)\n"
        "        P3 also: sample|seed|iteration|premerge|"
        "merge-iteration|apply\n"
        "      :grid=auto|direct|table|cache|full (:Gvalue), P3 only\n"
        "        auto uses the small primary-contribution table.\n"
        "      :rate=FACTOR (:AFACTOR), 0.0-1.0\n"
        "      :channel_l=FACTOR (:LFACTOR), 0.0-1.0\n"
        "    The corresponding SIXEL_PALETTE_SNAP_* environments\n"
        "    provide defaults.\n"
    },
    {
        'm',
        "mapfile",
        "-m FILE, --mapfile=FILE\n"
        "    transform image colors to match this set of colors. Accepts image files and palette\n"
        "    files in ACT, PAL, and GPL formats. Use TYPE:PATH (act:, pal:, pal-jasc:, pal-riff:,\n"
        "    gpl:) to force a format. Without TYPE the extension or file contents decide. TYPE:-\n"
        "    reads palette bytes from stdin (for example, gpl:-).\n"
        "    ACT/PAL/GPL entries are sRGB8, independent of -W and -U.\n"
        "    Selected CPU float jobs retain unrounded working palettes\n"
        "    for gamma or P3 output; byte-eligible jobs keep their fast path.\n"
        "    Image maps can require float application with byte sources.\n"
        "    This option is mutually exclusive with -b, -e, and -I. Repeating\n"
        "    -m is allowed; the last mapfile wins.\n"
    },
    {
        'M',
        "mapfile-output",
        "-M FILE, --mapfile-output=FILE\n"
        "    export the prepared palette as sRGB8, independently of -U.\n"
        "    Colors outside sRGB are clipped at this file boundary.\n"
        "    TYPE:PATH prefixes or file extensions (.act, .pal, .gpl)\n"
        "    choose the format. .pal defaults to JASC text; use pal-riff: for RIFF output. Writing\n"
        "    to '-' needs TYPE:PATH; TYPE:- sends the palette to stdout.\n"
    },
    {
        'e',
        "monochrome",
        "-e, --monochrome\n"
        "    output monochrome sixel image this option assumes the terminal background color is\n"
        "    black\n"
        "    This option is mutually exclusive with -b, -m, and -I. Repeating\n"
        "    -e is allowed.\n"
        "    Conflicts with update-policy=delta: unpainted background\n"
        "    cannot erase previous foreground pixels.\n"
    },
    {
        'k',
        "insecure",
        "-k, --insecure\n"
        "    skip HTTPS server certificate verification where supported.\n"
        "    This permits server impersonation and image tampering.\n"
        "    libcurl/libfetch require an initial lowercase https:// URL;\n"
        "    Emscripten ignores -k. Verification is normally enabled.\n"
    },
    {
        'i',
        "invert",
        "-i, --invert\n"
        "    assume the terminal background color is white, make sense only when -e option is\n"
        "    given\n"
    },
    {
        'I',
        "high-color",
        "-I, --high-color\n"
        "    output 15bpp sixel image\n"
        "    This option is mutually exclusive with -b, -m, and -e. Repeating\n"
        "    -I is allowed.\n"
        "    RGB frames may retain separate alpha-zero masks, including P3;\n"
        "    unresolved gamma packed alpha uses common frame normalization.\n"
    },
    {
        'u',
        "use-macro",
        "-u, --use-macro\n"
        "    define and invoke terminal macros; reuse animation frames on\n"
        "    later loops. Requires SIXEL and DECDMAC/DECINVM support.\n"
        "    -n suppresses automatic invocation; conflicts with -Z delta\n"
    },
    {
        'n',
        "macro-number",
        "-n MACRONO, --macro-number=MACRONO\n"
        "    define a SIXEL image at macro ID MACRONO without invoking it,\n"
        "    even with -u. Use -S to preload one frame from an animation.\n"
        "    MACRONO is 0..INT_MAX; the terminal may support a smaller range.\n"
        "    Repeating -n selects the last ID; conflicts with -Z delta\n"
    },
    {
        'C',
        "complexion-score",
        "-C COMPLEXIONSCORE, --complexion-score=COMPLEXIONSCORE\n"
        "    [[deprecated]] accepted but ignored.\n"
        "    The ignored argument is not numerically validated.\n"
    },
    {
        'g',
        "ignore-delay",
        "-g, --ignore-delay\n"
        "    render GIF animation without delay\n"
    },
    {
        'S',
        "static",
        "-S, --static\n"
        "    render animated GIF as a static image\n"
    },
    {
        'd',
        "diffusion",
        "-d DIFFUSION, --diffusion=DIFFUSION\n"
        "    choose diffusion method used with -p option (color reduction).\n"
        "    common sub-option:\n"
        "      deadzone=D          -> discard RGB corrections smaller than D\n"
        "      DD                  -> compact form; byte default 5, 0 off\n"
        "      Nonnegative finite decimals; auto and spatial kernels only.\n"
        "      Float32 keeps its existing default (no deadzone).\n"
        "      perturb=P           -> paired FS weight perturbation, 0.0-1.0\n"
        "                              (default 0.0; FS only)\n"
        "      UP                  -> short form of perturb\n"
        "      perturb_seed=S      -> signed 32-bit position seed (default 0)\n"
        "      RS                  -> short form of perturb_seed\n"
        "      other methods accept and ignore perturbation settings.\n"
        "      auto applies them only when it resolves to fs.\n"
        "      example: fs:perturb=0.5:scan=serpentine\n"
        "      band_overwrap=LINES -> overlap adjacent parallel bands\n"
        "                              (default depends on palette size)\n"
        "      OLINES              -> short form of band_overwrap\n"
        "      band_width=LINES    -> set the parallel dither band height\n"
        "                              (rounded to a multiple of six)\n"
        "      BLINES              -> short form of band_width\n"
        "      worker counts and affinity: see -=/--threading-policy\n"
        "    DIFFUSION is one of them:\n"
        "      auto       -> choose diffusion type automatically (default)\n"
        "        sub-option:\n"
        "          scan=SCANTYPE      -> auto, raster, or serpentine\n"
        "                                 (default raster)\n"
        "      none       -> do not diffuse\n"
        "      fs         -> Floyd-Steinberg method\n"
        "        sub-option:\n"
        "          scan=SCANTYPE      -> auto, raster, or serpentine\n"
        "                                 (default raster)\n"
        "      atkinson   -> Bill Atkinson's method\n"
        "        sub-option:\n"
        "          scan=SCANTYPE      -> auto, raster, or serpentine\n"
        "                                 (default raster)\n"
        "      jajuni     -> Jarvis, Judice & Ninke\n"
        "        sub-option:\n"
        "          scan=SCANTYPE      -> auto, raster, or serpentine\n"
        "                                 (default raster)\n"
        "      stucki     -> Stucki's method\n"
        "        sub-option:\n"
        "          scan=SCANTYPE      -> auto, raster, or serpentine\n"
        "                                 (default raster)\n"
        "      burkes     -> Burkes' method\n"
        "        sub-option:\n"
        "          scan=SCANTYPE      -> auto, raster, or serpentine\n"
        "                                 (default raster)\n"
        "      sierra     -> Sierra diffusion family\n"
        "        sub-option:\n"
        "          variant=LEVEL  -> 1, 2, or 3 (default 1)\n"
        "          scan=SCANTYPE      -> auto, raster, or serpentine\n"
        "                                 (default raster)\n"
        "      a_dither   -> positionally stable arithmetic dither\n"
        "        sub-option:\n"
        "          strength=VALUE      -> floating point amplitude\n"
        "                                 (auto; 256 colors: 0.150)\n"
        "          TVALUE              -> short form of strength\n"
        "          scan=SCANTYPE      -> auto, raster, or serpentine\n"
        "                                 (default raster)\n"
        "      x_dither   -> positionally stable arithmetic xor based dither\n"
        "        sub-option:\n"
        "          strength=VALUE      -> floating point amplitude\n"
        "                                 (auto; 256 colors: 0.100)\n"
        "          TVALUE              -> short form of strength\n"
        "          scan=SCANTYPE      -> auto, raster, or serpentine\n"
        "                                 (default raster)\n"
        "      bluenoise  -> tileable blue-noise ordered dither\n"
        "        sub-option:\n"
        "          strength=VALUE      -> floating point amplitude\n"
        "                                 (auto; 256 colors: 0.055)\n"
        "          gradient_factor=VALUE\n"
        "                               -> gamma for gradient attenuation\n"
        "                                  (<=0 disables; default 0)\n"
        "          GVALUE              -> short form of gradient_factor\n"
        "          phase=X,Y           -> phase offsets for blue-noise tile\n"
        "          seed=SEED           -> phase seed when phase is omitted\n"
        "          channel=CHANNEL     -> mono or rgb (default mono)\n"
        "          size=SIZE           -> 64 (embedded tile size)\n"
        "          scan=SCANTYPE       -> auto, raster, or serpentine\n"
        "                                 (default raster)\n"
        "      lso2       -> libsixel variable error diffusion tables\n"
        "        with a GPU, RGB8 serpentine runs four spatial phases\n"
        "        sub-option:\n"
        "          scan=SCANTYPE      -> auto, raster, or serpentine\n"
        "                                 (default serpentine)\n"
        "          gain=standard|small-error -> GPU sender gain\n"
        "      fs, atkinson, jajuni, stucki, burkes and sierra also run\n"
        "        four spatial phases on a GPU with RGB8 input, unless\n"
        "        perturb is set or the carry clamp is none\n"
        "      compact suboption names (uppercase letter + value):\n"
        "        all methods: scan=N, band_overwrap=O, band_width=B,\n"
        "                     deadzone=D, perturb=U, perturb_seed=R\n"
        "        lso2: gain=G\n"
        "        sierra: variant=V\n"
        "        a_dither, x_dither: strength=T\n"
        "        bluenoise: strength=T, gradient_factor=G, phase=P,\n"
        "          seed=S, channel=C, size=Z\n"
    },
    {
        'f',
        "find-largest",
        "-f FINDTYPE, --find-largest=FINDTYPE\n"
        "    choose Heckbert split direction; explicit -p is not required.\n"
        "      auto -> norm unless a profile supplies another default\n"
        "      norm -> native channel ranges weighted by color space\n"
        "      lum  -> BT.601 for RGB; double norm lightness weight for Lab\n"
        "      pca  -> first principal component\n"
        "    Norm ratios: CIELAB 2/1/1, DIN99d 2/1/1, RGB/OKLab 1/1/1.\n"
        "    heckbert:weights overrides norm/lum; cut selects median or SSE.\n"
    },
    {
        's',
        "select-color",
        "-s SELECTTYPE, --select-color=SELECTTYPE\n"
        "    select final Heckbert cluster representatives, including Ward.\n"
        "      auto      -> average with dither; histogram with none\n"
        "      center    -> midpoint of member channel extrema\n"
        "      average   -> unweighted mean of distinct retained colors\n"
        "      histogram -> occurrence-weighted mean\n"
        "    Byte representatives round half up; floats stay fractional.\n"
        "    Explicit values require Heckbert; other solvers require auto.\n"
        "    Fixed palettes and reuse bypass -s; explicit -p is not required.\n"
    },
    {
        'c',
        "crop",
        "-c REGION, --crop=REGION\n"
        "    crop source image to fit the specified geometry. REGION should be formatted as\n"
        "    '%dx%d+%d+%d'\n"
    },
    {
        'w',
        "width",
        "-w WIDTH, --width=WIDTH\n"
        "    resize image to specified width WIDTH is represented by the following syntax\n"
        "                                 auto       -> preserving aspect ratio (default)\n"
        "                                 <number>%  -> scale width with given percentage\n"
        "                                 <number>   -> scale width with pixel counts\n"
        "                                 <number>c  -> scale width with terminal cell count\n"
        "                                 <number>px -> scale width with pixel counts\n"
    },
    {
        'h',
        "height",
        "-h HEIGHT, --height=HEIGHT\n"
        "    resize image to specified height HEIGHT is represented by the following syntax\n"
        "                                 auto       -> preserving aspect ratio (default)\n"
        "                                 <number>%  -> scale height with given percentage\n"
        "                                 <number>   -> scale height with pixel counts\n"
        "                                 <number>c  -> scale height with terminal cell count\n"
        "                                 <number>px -> scale height with pixel counts\n"
    },
    {
        'r',
        "resampling",
        "-r RESAMPLINGTYPE, --resampling=RESAMPLINGTYPE\n"
        "    choose resampling filter used with -w or -h option (scaling) RESAMPLINGTYPE is one of\n"
        "    them:\n"
        "      nearest  -> Nearest-Neighbor method\n"
        "      gaussian -> Gaussian filter\n"
        "      hanning  -> Hanning filter\n"
        "      hamming  -> Hamming filter\n"
        "      bilinear -> Bilinear filter (default)\n"
        "      welsh    -> Welsh filter\n"
        "      bicubic  -> Bicubic filter\n"
        "      lanczos2 -> Lanczos-2 filter\n"
        "      lanczos3 -> Lanczos-3 filter\n"
        "      lanczos4 -> Lanczos-4 filter\n"
    },
    {
        'q',
        "quality",
        "-q QUALITYMODE, --quality=QUALITYMODE\n"
        "    select quality of color quanlization.\n"
        "      auto -> decide quality mode automatically (default)\n"
        "      low  -> low quality and high speed mode\n"
        "      high -> high quality and low speed mode\n"
        "      full -> full quality and careful speed mode\n"
    },
    {
        '~',
        "lookup-policy",
        "-~ LOOKUPPOLICY, --lookup-policy=LOOKUPPOLICY\n"
        "    choose histogram lookup width LOOKUPPOLICY is one of them:\n"
        "      auto      -> exact VP-tree lookup (default)\n"
        "      5bit      -> force classic 5-bit buckets\n"
        "        sub-option:\n"
        "          :packing=linear|morton|hilbert (:Pvalue)\n"
        "          :shared_instance=0|1 (:S0 or :S1)\n"
        "          0 -> build worker-local lookup state\n"
        "          1 -> share one lookup state across workers\n"
        "      6bit      -> favor 6-bit RGB buckets\n"
        "        sub-option:\n"
        "          :packing=linear|morton|hilbert (:Pvalue)\n"
        "          :shared_instance=0|1 (:S0 or :S1)\n"
        "          0 -> build worker-local lookup state\n"
        "          1 -> share one lookup state across workers\n"
        "      none      -> disable LUT caching and scan directly\n"
        "      certlut   -> certified hierarchical lookup tree with zero error\n"
        "        sub-option:\n"
        "          :shared_instance=0|1 (:S0 or :S1)\n"
        "          0 -> build worker-local lookup state\n"
        "          1 -> share one lookup state across workers\n"
        "      eytzinger -> projected binary tree lookup\n"
        "      fhedt      -> Voronoi grid built via 3D EDT with optional boundary refinement\n"
        "        sub-option:\n"
        "          :resolution=64|128|256 (:Rvalue)\n"
        "          :refine=0|1 (:F0 or :F1)\n"
        "          :weights=auto|L/A/B (:W3/1/1; default auto)\n"
        "          auto -> Lab/OKLab 3/1/1, DIN99d 2/1/1, RGB 1/1/1\n"
        "          RGB spaces use R/G/B; other spaces use L/a/b\n"
        "          ratios scale normalized axes before squaring (float32)\n"
        "          :shared=0|1 (:S0 or :S1)\n"
        "          :dist2=0|1 (:D0 or :D1)\n"
        "          :cache=0|1 (:C0 or :C1)\n"
        "          :tile_xy=1..1024 (:Xvalue)\n"
        "          :tile_depth=1..1024 (:Tvalue)\n"
        "          :first_touch=0|1 (:O0 or :O1)\n"
        "          worker affinity: -= *:pin=0|1\n"
        "      delaunay  -> exact Delaunay graph walk lookup\n"
        "      blockcull -> exact scan after per-block candidate culling\n"
        "      gridlut -> exact RGB cell candidate lookup\n"
        "      ordered -> exact distance-ordered candidate lookup\n"
        "      vptree    -> VP-tree lookup built from palette entries\n"
        "      rbc       -> Random Ball Cover cluster pruning\n"
        "      mahalanobis -> exhaustive normalized scan in RBC cluster order\n"
        "    CLI sub-options override their SIXEL_LOOKUP_* environments.\n"
    },
    {
        'G',
        "gpu-policy",
        "-G POLICY[:KEY=VALUE], --gpu-policy=POLICY[:KEY=VALUE]\n"
        "    choose upper-level GPU accelerator policy:\n"
        "      off   -> keep the CPU path (default)\n"
        "      auto  -> try eligible GPU stages, with CPU fallback\n"
        "      offload -> move eligible stages to the GPU even when\n"
        "               slower, with CPU fallback\n"
        "      force -> require a supported GPU path and fail otherwise\n"
        "    encoder sub-option:\n"
        "      :palette_threshold=PIXELS (:PPIXELS)\n"
        "      set the auto-policy minimum for positional palette apply\n"
        "      :body_threshold=PIXELS (:BPIXELS)\n"
        "      set the auto-policy minimum for GPU SIXEL body spelling\n"
        "    gates -Qkmeans:backend=gpu|auto and eligible GPU stages\n"
        "    -d auto resolves FS or Atkinson before GPU selection\n"
        "    RGB8 GPU lookup auto uses ordered for spatial diffusion\n"
        "    and direct search for positional palette apply\n"
    },
    {
        'j',
        "runtime-policy",
        "-j POLICY[:KEY=VALUE], --runtime-policy=POLICY[:KEY=VALUE]\n"
        "    select the SIMD ceiling: auto, none/scalar, sse2, avx, avx2,\n"
        "    neon, dotprod, or i8mm.\n"
        "    encoder sub-options:\n"
        "      :colorspace_min=PIXELS (:CPIXELS)\n"
        "      :sample_min=PIXELS (:SPIXELS)\n"
        "      :parallel_factor=ROWS (:FROWS)\n"
        "      :resize_precision=preserve|linear|float (:RVALUE)\n"
        "      :scale_min_bytes=BYTES (:BBYTES)\n"
    },
    {
        'x',
        "diagnostics",
        "-x MODE[:KEY=VALUE], --diagnostics=MODE[:KEY=VALUE]\n"
        "    select human-readable or stable code diagnostics.\n"
        "    MODE is human (default) or code.\n"
        "    sub-options:\n"
        "      :quiet=0|1 (:Q0|:Q1)\n"
        "      :prefix_suggestions=0|1 (:P0|:P1)\n"
        "      :fuzzy_suggestions=0|1 (:F0|:F1)\n"
        "      :path_suggestions=0|1 (:S0|:S1)\n"
        "      :force_colors=0|1 (:C0|:C1)\n"
        "      :trace_topic=LIST (:TLIST; comma-separated)\n"
        "      :handoff_trace=0|1 (:H0|:H1)\n"
        "      :psd_trace=0|1 (:D0|:D1)\n"
        "      :psd_header_only=0|1 (:E0|:E1)\n"
        "      :abort_trace=0|1 (:A0|:A1)\n"
        "      :log_lines=1..2147483647 (:NVALUE)\n"
    },
    {
        'J',
        "log-path",
        "-J PATH, --log-path=PATH\n"
        "    write the shared JSON timeline log to PATH.\n"
        "    This overrides SIXEL_LOG_PATH.\n"
    },
    {
        'y',
        "clipboard-policy",
        "-y POLICY[:KEY=VALUE], --clipboard-policy=POLICY[:KEY=VALUE]\n"
        "    select the clipboard backend: system (default) or file.\n"
        "    file sub-option:\n"
        "      :directory=PATH (:DPATH)\n"
        "    CLI settings override SIXEL_CLIPBOARD_BACKEND and\n"
        "    SIXEL_CLIPBOARD_FILE_DIR.\n"
    },
    {
        'z',
        "terminal-policy",
        "-z 0|1, --terminal-policy=0|1\n"
        "    hide the terminal cursor during animated TTY output when set\n"
        "    to 1. The library default is 0; img2sixel uses 1 when neither\n"
        "    this option nor SIXEL_ANIMATION_HIDE_CURSOR is configured.\n"
    },
    {
        'K',
        "completion-policy",
        "-K auto[:KEY=PATH], --completion-policy=auto[:KEY=PATH]\n"
        "    select completion source and install paths. Sub-options:\n"
        "      :bash_path=PATH (:BPATH)\n"
        "      :zsh_path=PATH (:ZPATH)\n"
        "      :directory=PATH (:DPATH)\n"
        "      :home=PATH (:HPATH)\n"
        "    CLI settings override the corresponding IMG2SIXEL_COMPLETION_*\n"
        "    environment variables.\n"
    },
    {
        'l',
        "loop-control",
        "-l LOOPMODE, --loop-control=LOOPMODE\n"
        "    select loop control mode for GIF animation.\n"
        "      auto    -> honor the setting of GIF header (default)\n"
        "      force   -> always enable loop\n"
        "      disable -> always disable loop\n"
    },
    {
        'T',
        "start-frame",
        "-T FRAME_NO, --start-frame=FRAME_NO\n"
        "    set the animation start frame index for supported loaders. Positive values and zero\n"
        "    select from the beginning, negative values count from the end (-1 is the last frame).\n"
    },
    {
        't',
        "palette-type",
        "-t PALETTETYPE, --palette-type=PALETTETYPE\n"
        "    select palette color space type\n"
        "      auto -> choose palette type automatically (default)\n"
        "      hls  -> use HLS color space\n"
        "      rgb  -> use RGB color space\n"
    },
    {
        'b',
        "builtin-palette",
        "-b BUILTINPALETTE, --builtin-palette=BUILTINPALETTE\n"
        "    select built-in palette type\n"
        "      xterm16    -> X default 16 color map\n"
        "      xterm256   -> X default 256 color map\n"
        "      vt340mono  -> VT340 monochrome map\n"
        "      vt340color -> VT340 color map\n"
        "      gray1      -> 1bit grayscale map\n"
        "      gray2      -> 2bit grayscale map\n"
        "      gray4      -> 4bit grayscale map\n"
        "      gray8      -> 8bit grayscale map\n"
        "      oklch-lattice256 -> OKLCh lattice 256color map\n"
        "    This option is mutually exclusive with -m, -e, and -I. Repeating\n"
        "    -b is allowed; the last built-in palette wins.\n"
    },
    {
        'E',
        "encode-policy",
        "-E ENCODEPOLICY, --encode-policy=ENCODEPOLICY\n"
        "    select encoding policy\n"
        "      auto -> choose encoding policy automatically (default)\n"
        "      fast -> encode as fast as possible\n"
        "      size -> encode to as small sixel sequence as possible\n"
    },
    {
        'B',
        "bgcolor",
        "-B BGCOLOR, --bgcolor=BGCOLOR\n"
        "    specify background color BGCOLOR is represented by the following syntax #rgb #rrggbb\n"
        "    #rrrgggbbb #rrrrggggbbbb rgb:r/g/b rgb:rr/gg/bb rgb:rrr/ggg/bbb rgb:rrrr/gggg/bbbb\n"
    },
    {
        'N',
        "background-policy",
        "-N POLICY, --background-policy=POLICY\n"
        "    choose the background source used for alpha composition\n"
        "      file_first     -> prefer PNG bKGD or the GIF background\n"
        "                        (default)\n"
        "      explicit_first -> prefer -B, SIXEL_BGCOLOR, or OSC 11\n"
        "    an explicit -L background_policy overrides this option.\n"
        "    this option overrides SIXEL_BACKGROUND_POLICY.\n"
    },
    {
        'A',
        "alpha-policy",
        "-A ALPHAPOLICY, --alpha-policy=ALPHAPOLICY\n"
        "    choose source alpha and omitted SIXEL pixel policy\n"
        "      auto      -> clear by default; select keep for transparent\n"
        "                   offset or 6delta output (default)\n"
        "      composite -> composite source alpha over the resolved\n"
        "                   background. Sources are -B, OSC 11,\n"
        "                   and supported file backgrounds. If unresolved,\n"
        "                   fall back to keep\n"
        "      clear     -> preserve alpha-zero and emit DCS P2=0, requesting\n"
        "                   the terminal to clear omitted pixels\n"
        "      keep      -> preserve alpha-zero and emit DCS P2=1, requesting\n"
        "                   the terminal to keep existing pixels\n"
        "    semi-transparent pixels are composited when a background is\n"
        "    available because SIXEL cannot represent partial alpha.\n"
        "    P2 rendering details are terminal-dependent.\n"
    },
    {
        '+',
        "transparent-offset",
        "-+ LEFT,TOP, --transparent-offset=LEFT,TOP\n"
        "    add transparent left/top pixel offset with DCS P2=1 image-plane\n"
        "    reuse\n"
        "    (0,0 disables the offset; requires alpha-policy=auto or keep)\n"
    },
    {
        'Z',
        "update-policy",
        "-Z POLICY, --update-policy=POLICY\n"
        "    choose full, delta or progressive presentation.\n"
        "      full  -> disable temporal keeps (default)\n"
        "      delta -> enable 6delta; requires alpha-policy=auto or keep\n"
        "      progressive -> refine one composed still; animation frame 0\n"
        "        by default (-T selects another frame).\n"
        "    delta suboptions: progressive=1|0 (:P1 or :P0),\n"
        "                      threshold=0..255 (:Tvalue),\n"
        "                      compare=target|query (:Cvalue, default target),\n"
        "                      error=diffuse|skip (:Evalue).\n"
        "                      byte_weight=0..10000 (:Wvalue, default 0/off)\n"
        "    W charges squared RGB distance per estimated output byte, as in\n"
        "    -Zdelta:W65. It applies after T, in every error diffusion on the\n"
        "    CPU and Metal with RGB8. Elsewhere it has no effect.\n"
        "    Residual controls (delta only):\n"
        "      residual=0|1 (:Rvalue, default 0)\n"
        "      threshold_metric=auto|max|rgb241 (:Dvalue, default auto)\n"
        "      residual_threshold=0..255 (:Hvalue, default 1.5)\n"
        "      residual_keep_threshold=0..255 (:Kvalue, default 0)\n"
        "      residual_frames=1..255 (:Fvalue, default 3)\n"
        "    Frame-based refresh (delta only, off by default):\n"
        "      -Zdelta:T48:G1    spatial refresh, defaults to J1:L4:A1\n"
        "      refresh=0..10000 (:Jvalue, encoded frames, 0 disables)\n"
        "      refresh_mask=bluenoise|horizontal8"
        " (:Bvalue, default bluenoise)\n"
        "        horizontal8 supports A0/A1 and G1-G4; no custom periods.\n"
        "      refresh_floor=0..255 (:Lvalue, small-error keep floor)\n"
        "      refresh_curve=0|1|2 (:Avalue, uniform/inverse/inverse square)\n"
        "      refresh_spatial=0..4 (:Gvalue, 0 disables spatial adjustment)\n"
        "    Spatial refresh uses threads, L4 and A1. All RGB8 dithers work.\n"
        "    Refresh is incompatible with residual=1 and progressive=1.\n"
        "    delta:R1:T8 lowers T in persistent residual cells. Auto metric\n"
        "    selects rgb241 for R1, max otherwise. Requires opaque full-plane\n"
        "    gamma RGB8, RGB output, none/a_dither/x_dither/bluenoise; no P1.\n"
        "    No extra packets; F counts successful input observations.\n"
        "    delta:P1 pairs each update with a disjoint repair image,\n"
        "    using its own palette within the same source interval.\n"
        "    Progressive controls (also accepted by delta):\n"
        "      stop_threshold=auto|0..1e154 (:Svalue, default auto)\n"
        "      max_passes=0..4294967295 (:Nvalue, default 0)\n"
        "      max_seconds=nonnegative finite seconds (:Mvalue, default 5)\n"
        "    Stop distance is in -W, not Delta E00; auto is -W-dependent.\n"
        "    Passes include the initial image; 0 disables each resource cap.\n"
        "    Time starts after that image is accepted, including bind work.\n"
        "    Each animation source resets its limits; its final tail does not.\n"
        "    Reaching a cap succeeds without certifying quality (-v reports\n"
        "    the stop reason). An admitted output packet always completes.\n"
        "    Full accepts no suffixes; delta limits do not enable repairs.\n"
        "    Defaults: threshold=0, error=diffuse. At 0 the early keep\n"
        "    requires exact RGB; later keeps compare palette error.\n"
        "    Larger thresholds trade freshness for fewer lookups.\n"
        "    Progressive defaults off for delta; when on, use measured\n"
        "    output capacity and frame slack, then refine the final frame.\n"
        "    -g skips intermediate repairs. Direct frame APIs stay paced\n"
        "    by their caller. Eligible repair stages can use Metal.\n"
        "    Progressive requires generated palettes; it conflicts with\n"
        "    -e, -I, -b, -m, -O, -@, -u, -n, -P, offsets\n"
        "    and PNG snapshots. -Z full discards retained history.\n"
        "    full preserves the source-alpha policy.\n"
        "    delta conflicts with -e, -O, -@, -u, -n and PNG snapshots.\n"
        "    Opaque -b gray1 is supported.\n"
    },
    {
        'P',
        "penetrate",
        "-P, --penetrate\n"
        "    [[deprecated]] penetrate GNU Screen using DCS pass-through sequence\n"
    },
    {
        'D',
        "pipe-mode",
        "-D, --pipe-mode\n"
        "    [[deprecated]] read source images from stdin continuously\n"
    },
    {
        'v',
        "verbose",
        "-v, --verbose\n"
        "    show debugging info and the planner DAG (DAG = Directed Acyclic Graph).\n"
    },
    {
        'L',
        "loaders",
        "-L LIST, --loaders=LIST\n"
        "    choose loader priority order LIST is a comma separated list of loader names (prefixes\n"
        "    accepted). libpng/libjpeg/libwebp/coregraphics/builtin support\n"
        "                               :orientation=0|1 (or "
        ":O0/:O1, default 1).\n"
        "                               all loaders support\n"
        "                               :background_policy=POLICY (:Pvalue)\n"
        "                               and :background_colorspace=SPACE "
        "(:Cvalue),\n"
        "                               :cms_target=SPACE (:Tvalue), and\n"
        "                               :prefer_8bit=0|1 (:V0/:V1), and\n"
        "                               :cms_bpc=0|1 (:L0/:L1, default 0),\n"
        "                               :cms_intent=INTENT[+INTENT][!]\n"
        "                               (:Rvalue); when final, use !! to\n"
        "                               also disable loader fallbacks.\n"
        "                               :hdr_fallback_profile=PROFILE\n"
        "                               (:Fvalue) selects srgb-linear or\n"
        "                               srgb; :hdr_exposure=EV (:Xvalue)\n"
        "                               applies finite EV stops;\n"
        "                               :hdr_tonemap=MODE (:Hvalue)\n"
        "                               selects auto, none or reinhard;\n"
        "                               builtin/libpng: :hdr_source=NAME (:S),\n"
        "                               :hdr_reference_white=NITS (:I),\n"
        "                               :hdr_peak_luminance=NITS (:M);\n"
        "                               :hdr_header_exposure=0|1\n"
        "                               (:U0/:U1) controls HDR metadata;\n"
        "                               :osc11_query=0|1 (:Q0/:Q1)\n"
        "                               controls background probing;\n"
        "                               :osc11_timeout=MILLISECONDS\n"
        "                               (:Wvalue) controls its wait;\n"
        "                               :thumbnail_size=PIXELS (:Zvalue)\n"
        "                               controls thumbnail resolution.\n"
        "                               PNG-capable loaders support\n"
        "                               :trns_keycolor=0|1 (:K0/:K1).\n"
        "                               libpng supports\n"
        "                               :chrm_arithmetic=auto|double|512bit\n"
        "                               (:Avalue, default auto) for its\n"
        "                               selected cHRM matrix only.\n"
        "                               librsvg supports\n"
        "                               :relative_resources=0|1 (:A0/:A1)\n"
        "                               and :stdin_svgz=0|1 (:S0/:S1).\n"
        "                               libwebp supports\n"
        "                               :max_output_frames=COUNT "
        "(:MCOUNT).\n"
        "                               coregraphics supports\n"
        "                               :cache_max_bytes=BYTES "
        "(:MBYTES).\n"
        "                               builtin supports PAM policies\n"
        "                               :pam_duplicate_keys=0|1 (:D0/:D1),\n"
        "                               :pam_endhdr_tokens=0|1 (:G0/:G1),\n"
        "                               :pam_large_header=0|1 (:J0/:J1),\n"
        "                               and PNM policies\n"
        "                               :pnm_trailing_data=0|1 (:N0/:N1),\n"
        "                               :pnm_truncated_ascii=0|1 (:Y0/:Y1).\n"
        "                               libpng/libjpeg/libwebp/libtiff/builtin support\n"
        "                               :cms_engine=none|auto|builtin|lcms2|"
        "colorsync (or :Evalue,\n"
        "                               default auto). builtin supports\n"
        "                               :bmp_info40_mode=MODE (or :BMODE).\n"
        "                               WIC supports :ico_minsize=SIZE (or :ISIZE) to choose\n"
        "                               the smallest ICO frame with edge >= SIZE. Append \"!\" to\n"
        "                               disable fallbacks.\n"
        "    environment defaults use scope:suboption=variable. common\n"
        "    applies to every supporting loader; an explicit suboption wins.\n"
        "      common:background_policy=SIXEL_BACKGROUND_POLICY\n"
        "      common:background_colorspace="
        "SIXEL_LOADER_BACKGROUND_COLORSPACE\n"
        "      common:cms_target=SIXEL_LOADER_CMS_TARGET_COLORSPACE\n"
        "      common:prefer_8bit=SIXEL_LOADER_PREFER_8BIT\n"
        "      common:cms_intent=SIXEL_LOADER_CMS_RENDERING_INTENT\n"
        "      common:hdr_fallback_profile="
        "SIXEL_LOADER_HDR_FALLBACK_PROFILE\n"
        "      common:hdr_exposure=SIXEL_LOADER_HDR_EXPOSURE_EV\n"
        "      common:cms_bpc=SIXEL_LOADER_CMS_BPC\n"
        "      common:hdr_tonemap=SIXEL_LOADER_HDR_TONEMAP\n"
        "      builtin:hdr_source="
        "SIXEL_LOADER_BUILTIN_HDR_SOURCE\n"
        "      builtin:hdr_reference_white="
        "SIXEL_LOADER_BUILTIN_HDR_REFERENCE_WHITE\n"
        "      builtin:hdr_peak_luminance="
        "SIXEL_LOADER_BUILTIN_HDR_PEAK_LUMINANCE\n"
        "      libpng:hdr_source="
        "SIXEL_LOADER_LIBPNG_HDR_SOURCE\n"
        "      libpng:hdr_reference_white="
        "SIXEL_LOADER_LIBPNG_HDR_REFERENCE_WHITE\n"
        "      libpng:hdr_peak_luminance="
        "SIXEL_LOADER_LIBPNG_HDR_PEAK_LUMINANCE\n"

        "      common:hdr_header_exposure="
        "SIXEL_LOADER_HDR_USE_HEADER_EXPOSURE\n"
        "      common:osc11_query=SIXEL_LOADER_OSC11_BG_QUERY\n"
        "      common:osc11_timeout="
        "SIXEL_LOADER_OSC11_BG_QUERY_TIMEOUT_MS\n"
        "      common:thumbnail_size=SIXEL_THUMBNAILER_HINT_SIZE\n"
        "      common:trns_keycolor="
        "SIXEL_LOADER_LIBPNG_USE_TRNS_KEYCOLOR\n"
        "      libpng:cms_engine=SIXEL_LOADER_LIBPNG_CMS_ENGINE\n"
        "      libpng:chrm_arithmetic="
        "SIXEL_LOADER_LIBPNG_CHRM_ARITHMETIC\n"
        "      libpng:orientation=SIXEL_LOADER_LIBPNG_ORIENTATION\n"
        "      libjpeg:cms_engine=SIXEL_LOADER_LIBJPEG_CMS_ENGINE\n"
        "      libjpeg:orientation=SIXEL_LOADER_LIBJPEG_ORIENTATION\n"
        "      libwebp:cms_engine=SIXEL_LOADER_LIBWEBP_CMS_ENGINE\n"
        "      libwebp:orientation=SIXEL_LOADER_LIBWEBP_ORIENTATION\n"
        "      libwebp:max_output_frames="
        "SIXEL_LOADER_LIBWEBP_MAX_OUTPUT_FRAMES\n"
        "      coregraphics:orientation="
        "SIXEL_LOADER_COREGRAPHICS_ORIENTATION\n"
        "      coregraphics:cache_max_bytes="
        "SIXEL_LOADER_COREGRAPHICS_CACHE_MAX_BYTES\n"
        "      libtiff:cms_engine=SIXEL_LOADER_LIBTIFF_CMS_ENGINE\n"
        "      librsvg:relative_resources="
        "SIXEL_LOADER_LIBRSVG_ALLOW_RELATIVE_RESOURCES\n"
        "      librsvg:stdin_svgz="
        "SIXEL_LOADER_LIBRSVG_ALLOW_STDIN_SVGZ\n"
        "      builtin:cms_engine=SIXEL_LOADER_BUILTIN_CMS_ENGINE\n"
        "      builtin:orientation=SIXEL_LOADER_BUILTIN_ORIENTATION\n"
        "      builtin:pam_duplicate_keys="
        "SIXEL_LOADER_PAM_ALLOW_DUPLICATE_REQUIRED_KEYS\n"
        "      builtin:pam_endhdr_tokens="
        "SIXEL_LOADER_PAM_ALLOW_ENDHDR_TRAILING_TOKENS\n"
        "      builtin:pam_large_header="
        "SIXEL_LOADER_PAM_ALLOW_LARGE_HEADER\n"
        "      builtin:pnm_trailing_data="
        "SIXEL_LOADER_PNM_ALLOW_TRAILING_DATA\n"
        "      builtin:pnm_truncated_ascii="
        "SIXEL_LOADER_PNM_ALLOW_TRUNCATED_ASCII\n"
        "      builtin:bmp_info40_mode="
        "SIXEL_LOADER_BUILTIN_BMP_INFO40_MODE\n"
        "      wic:ico_minsize=SIXEL_LOADER_WIC_ICO_MINSIZE\n"
        "    HDR source/white/peak fallbacks: SIXEL_LOADER_HDR_SOURCE,\n"
        "    SIXEL_LOADER_HDR_REFERENCE_WHITE, SIXEL_LOADER_HDR_PEAK_LUMINANCE.\n"
        "    See Environment variables below for fallback and legacy names.\n"
    },
    {
        '#',
        "cms-engine",
        "-# ENGINE, --cms-engine=ENGINE\n"
        "    set default loader CMS backend for this process (SIXEL_LOADER_CMS_ENGINE).\n"
        "      Default: auto. Use none for legacy unmanaged interpretation.\n"
        "      none      -> disable loader CMS.\n"
        "      auto      -> prefer lcms2, then ColorSync (macOS), then builtin.\n"
        "      builtin   -> force builtin backend.\n"
        "      lcms2     -> force lcms2 backend.\n"
        "      colorsync -> force ColorSync backend.\n"
    },
    {
        '@',
        "drcs",
        "-@ MMV:CHARSET:PATH, --drcs=MMV:CHARSET:PATH\n"
        "    emit experimental DRCS-SIXEL glyph definitions to the normal\n"
        "    output. MMV selects ISO 2022 (0) or Unicode mapping 1..3\n"
        "    (default 2). CHARSET selects the starting set (default 1):\n"
        "      MMV=0: 1..126; MMV=1: 1..63; MMV=2: 1..158; MMV=3: 1..697.\n"
        "    PATH receives display characters, not glyph definitions.\n"
        "    Use \"-\" for stdout; blank/omitted suppresses character output.\n"
        "    Requires /dev/tty pixel geometry; incompatible with -u/-n.\n"
        "    Conflicts with update-policy=delta: glyph definitions do not\n"
        "    perform retained-display-plane updates.\n"
    },
    {
        'O',
        "ormode",
        "-O, --ormode\n"
        "    enables sixel output in \"ormode\"\n"
        "    Conflicts with update-policy=delta: P2=5 does not carry\n"
        "    the omitted-pixel preservation used by delta.\n"
    },
    {
        'X',
        "clustering-colorspace",
        "-X COLORSPACE, --clustering-colorspace=COLORSPACE\n"
        "    choose palette clustering color space\n"
        "    applies to generated palettes, including float image maps\n"
        "    ignored for -b, -e, and structured -m palettes\n"
        "      auto   -> follow the working color space (default)\n"
        "      srgb  -> sRGB gamma\n"
        "      srgb-linear -> linear-light sRGB\n"
        "      oklab  -> OKLab color space\n"
        "      lab-d65 -> CIELAB D65 color space\n"
        "      din99d -> DIN99d color space\n"
        "      icc:FILE -> encoded RGB of a matrix/TRC ICC profile\n"
    },
    {
        'W',
        "working-colorspace",
        "-W COLORSPACE, --working-colorspace=COLORSPACE\n"
        "    choose internal working color space\n"
        "      auto   -> follow the input frame color space (default)\n"
        "      srgb  -> encoded sRGB at the selected precision\n"
        "      srgb-linear -> linear-light sRGB in float32\n"
        "      oklab  -> OKLab in float32\n"
        "      lab-d65 -> CIELAB D65 in float32\n"
        "      din99d -> DIN99d in float32\n"
        "      icc:FILE -> encoded RGB of a matrix/TRC ICC profile\n"
    },
    {
        'U',
        "output-colorspace",
        "-U COLORSPACE, --output-colorspace=COLORSPACE\n"
        "    choose output color space\n"
        "      srgb   -> sRGB (default)\n"
        "      srgb-linear -> linear-light sRGB\n"
        "      smpte-c -> SMPTE-C gamma color space\n"
        "      display-p3 -> Display P3 "
        "(selected CPU palette/high-color paths)\n"
        "      a98-rgb -> Adobe RGB (1998), D65, power 563/256\n"
        "      dci-p3 -> P3 primaries, DCI white, power 2.6\n"
        "      icc[:path=FILE] -> RGB ICC endpoint (compact :PFILE)\n"
        "    icc: path=P; SIXEL_OUTPUT_COLORSPACE_ICC_PATH supplies default\n"
        "    icc: bpc=B accepts 0 (default) or 1.\n"
        "    SIXEL_OUTPUT_COLORSPACE_ICC_BPC supplies its default.\n"
        "    bpc=1 matches the input ICC black to the output ICC black\n"
        "    before palette construction. Requires relative builtin CMS,\n"
        "    static RGB/RGBA PNG with ICC, float, and cms_bpc=0.\n"
        "    all: gamut=G accepts auto(default), clip, local-minde,\n"
        "         edge-seeker, ray-trace;\n"
        "    SIXEL_OUTPUT_COLORSPACE_GAMUT supplies its default.\n"
        "    mapping needs CPU float and a supported matrix/TRC gamut.\n"
        "    all: diffusion=input(default)|aim (compact D) diffuses toward\n"
        "         the shown in-gamut aim of out-of-gamut colors;\n"
        "         aim needs float32 error diffusion.\n"
        "    all: samples=mapped(default)|shown (compact S) clusters the\n"
        "         shown in-gamut aims instead of the mapped samples.\n"
        "    all: aim_method=exact(default)|lut|auto (compact M) evaluates\n"
        "         aims directly or through a verified 3D LUT.\n"
        "    SIXEL_OUTPUT_COLORSPACE_DIFFUSION, _SAMPLES and _AIM_METHOD\n"
        "    supply their defaults.\n"
        "    Named/ICC destinations use CPU float; ICC snap needs matrix/TRC.\n"
        "      auto[:timeout_ms=N] -> negotiate only with stdout's TTY\n"
        "    auto: timeout_ms=T, decimal 1..10000, default 200 ms per\n"
        "    exchange/write; file/pipe output uses srgb, no stderr fallback\n"
        "    auto cannot be combined with DRCS output (-@)\n"
        "    CLI overrides SIXEL_OUTPUT_COLORSPACE and the auto timeout\n"
        "    SIXEL_OUTPUT_COLORSPACE_AUTO_TIMEOUT_MS environment value\n"
        "    P3: effective float precision; -X/-W accept all five spaces;\n"
        "    -Qauto|kmeans|center|medoids|heckbert; any sampling;\n"
        "    lookup none/certlut/5bit/6bit/auto/vptree/delaunay/"
        "blockcull/gridlut/ordered/rbc/mahalanobis/eytzinger/fhedt;\n"
        "    binning: kmeans any, center none/exact/hard/auto,\n"
        "    medoids/heckbert none/auto;\n"
        "    none/CPU spatial or positional diffusion/auto;\n"
        "    none/ward merge; cover auto/off or soft/hard\n"
        "    destination-aware palette snap; no high-color snap\n"
        "    -m with the admitted solvers; -M exports sRGB8\n"
    },
    {
        '1',
        "show-completion",
        "-1 TARGET, --show-completion=TARGET\n"
        "    print shell completion script TARGET is one of [bash, zsh, all]\n"
    },
    {
        '2',
        "install-completion",
        "-2 TARGET, --install-completion=TARGET\n"
        "    install shell completion script TARGET is one of [bash, zsh, all]\n"
    },
    {
        '3',
        "uninstall-completion",
        "-3 TARGET, --uninstall-completion=TARGET\n"
        "    uninstall shell completion script TARGET is one of [bash, zsh, all]\n"
    },
    {
        '%',
        "env",
        "-% KEY=VALUE, --env=KEY=VALUE\n"
        "    set process environment variable before conversion. Repeatable.\n"
    },
    {
        'V',
        "version",
        "-V, --version\n"
        "    show version and license info\n"
    },
    {
        'H',
        "help",
        "-H, --help\n"
        "    show this help and available loaders\n"
    }
};

#if defined(__clang__)
# pragma clang diagnostic pop
#elif defined(__GNUC__) && !defined(__PCC__)
# pragma GCC diagnostic pop
#endif

/*
 * Environment variable help entries mirror the option table so we can
 * assemble the --help output without one gigantic literal.
 */
typedef struct {
    char const *name;
    char const *help;
} cli_env_help_t;

static cli_env_help_t const g_env_help_table[] = {
    {
        "SIXEL_OPTION_PREFIX_SUGGESTIONS",
        "toggle prefix disambiguation hints for ambiguous option values.\n"
        "Set to '1' (default) to print candidates or '0' to silence them.\n"
        "The -x *:prefix_suggestions value takes precedence."
    },
    {
        "SIXEL_OPTION_FUZZY_SUGGESTIONS",
        "toggle normalized Levenshtein suggestions after typos.\n"
        "Set to '1' (default) to show hints or '0' to disable them.\n"
        "The -x *:fuzzy_suggestions value takes precedence."
    },
    {
        "SIXEL_OPTION_PATH_SUGGESTIONS",
        "toggle filesystem diagnostics when a path cannot be resolved.\n"
        "Set to '1' to explain failures or '0' (default) to suppress them.\n"
        "The -x *:path_suggestions value takes precedence."
    },
    {
        "SIXEL_TRACE_TOPIC",
        "enable topic-scoped debug traces using comma-separated tokens.\n"
        "Example: 'path,suggestion' narrows diagnostics to those topics.\n"
        "The -x *:trace_topic=LIST value takes precedence."
    },
    {
        "SIXEL_ENCODE_HANDOFF_TRACE_MINIMAL",
        "emit minimal encode_handoff trace events for test contracts.\n"
        "Set to '1' to enable or '0' to disable it.\n"
        "The -x *:handoff_trace value takes precedence."
    },
    {
        "SIXEL_PSD_TRACE_ONLY",
        "enable PSD/PSB trace-only diagnostics shortcut.\n"
        "Set to '1' to enable or '0' to disable it, and only when\n"
        "SIXEL_TRACE_TOPIC includes 'psd_decode'.\n"
        "The -x *:psd_trace value takes precedence."
    },
    {
        "SIXEL_PSD_TRACE_HEADER_ONLY",
        "suppress verbose PSD trace lines while keeping LSXPSD1 header.\n"
        "Set to '1' to enable or '0' to disable it.\n"
        "The -x *:psd_header_only value takes precedence."
    },
    {
        "SIXEL_DIAG_MODE",
        "choose machine-readable diagnostics mode.\n"
        "Default 'human' omits the LSXCLI1 option-parse header.\n"
        "Set to 'code' to emit it for scripts and tests.\n"
        "The -x MODE value takes precedence."
    },
    {
        "SIXEL_DIAG_MODE_QUIET",
        "reduce option-parse stderr noise in code diagnostic mode.\n"
        "Only the exact value '1' enables compact invalid-argument text.\n"
        "The -x *:quiet value takes precedence."
    },
    {
        "SIXEL_STATUS_FORCE_COLORS",
        "force ANSI colorized diagnostics from status markup output.\n"
        "Set to '1' to emit color sequences without TTY detection.\n"
        "The -x *:force_colors value takes precedence."
    },
    {
        "SIXEL_CLIPBOARD_BACKEND",
        "select clipboard backend. Set to 'system' (default) to use the\n"
        "desktop clipboard or 'file' to use a file-backed fake clipboard.\n"
        "The legacy spelling 'fake' remains accepted. The\n"
        "-y/--clipboard-policy option takes precedence."
    },
    {
        "SIXEL_CLIPBOARD_FILE_DIR",
        "directory used by the fake clipboard backend when\n"
        "SIXEL_CLIPBOARD_BACKEND=file. The backend stores image/text payloads\n"
        "as files under this path. The -y file:directory=PATH suboption\n"
        "takes precedence."
    },
    {
        "SIXEL_OUTPUT_COLORSPACE",
        "img2sixel output color-space choice, including CLI-only auto.\n"
        "Explicit -U wins; empty means the srgb default. Set the timeout\n"
        "separately; this variable takes a base name without suboptions."
    },
    {
        "SIXEL_OUTPUT_COLORSPACE_GAMUT",
        "Output gamut policy: auto (clip), clip, local-minde, edge-seeker,\n"
        "ray-trace.\n"
        "Explicit -U gamut=G overrides this environment default."
    },
    {
        "SIXEL_OUTPUT_COLORSPACE_DIFFUSION",
        "Output gamut diffusion input: input (default) or aim.\n"
        "Explicit -U diffusion=D overrides this environment default."
    },
    {
        "SIXEL_OUTPUT_COLORSPACE_SAMPLES",
        "Output gamut clustering samples: mapped (default) or shown.\n"
        "Explicit -U samples=S overrides this environment default."
    },
    {
        "SIXEL_OUTPUT_COLORSPACE_AIM_METHOD",
        "Output gamut aim evaluation: exact (default), lut or auto.\n"
        "Explicit -U aim_method=M overrides this environment default."
    },
    {
        "SIXEL_OUTPUT_COLORSPACE_ICC_PATH",
        "ICC file path for -U icc. Explicit icc:path=FILE (icc:PFILE) wins."
    },
    {
        "SIXEL_OUTPUT_COLORSPACE_ICC_BPC",
        "Default for explicit ICC output black point compensation. "
        "Use icc:bpc=0 or icc:bpc=1 to override."
    },
    {
        "SIXEL_DECODER_INPUT_COLORSPACE_ICC_PATH",
        "ICC file path for sixel2png -T icc. Explicit path=FILE wins."
    },
    {
        "SIXEL_OUTPUT_COLORSPACE_AUTO_TIMEOUT_MS",
        "img2sixel auto exchange/write deadline in milliseconds.\n"
        "Decimal 1..10000; empty/unset defaults to 200.\n"
        "-Uauto:timeout_ms=N (or :TN) overrides this value."
    },
    {
        "IMG2SIXEL_COMPLETION_BASH",
        "override the bash completion source path. When set, completion\n"
        "commands load this file before packaged defaults. The\n"
        "-K auto:bash_path=PATH suboption takes precedence."
    },
    {
        "IMG2SIXEL_COMPLETION_ZSH",
        "override the zsh completion source path. Shares priority rules with\n"
        "the bash override. The -K auto:zsh_path=PATH suboption takes\n"
        "precedence."
    },
    {
        "IMG2SIXEL_COMPLETION_DIR",
        "provide a directory containing bash/img2sixel and zsh/_img2sixel\n"
        "entries. Consulted after shell-specific overrides. The\n"
        "-K auto:directory=PATH suboption takes precedence."
    },
    {
        "IMG2SIXEL_COMPLETION_HOME",
        "fake the home directory during completion install/remove steps to\n"
        "test workflows in sandboxed locations. The -K auto:home=PATH\n"
        "suboption takes precedence."
    },
    {
        "SIXEL_ABORT_TRACE",
        "dump abort backtraces when img2sixel terminates abnormally.\n"
        "Use 0 to disable or 1 to enable it. Unset, empty, or invalid\n"
        "values keep the enabled default. The -x *:abort_trace=0|1\n"
        "suboption takes precedence."
    },
    {
        "SIXEL_BGCOLOR",
        "specify background color.\n"
        "overrided by -B(--bgcolor) option.\n"
        "represented by the following syntax:\n"
        "#rgb\n"
        "#rrggbb\n"
        "#rrrgggbbb\n"
        "#rrrrggggbbbb\n"
        "rgb:r/g/b\n"
        "rgb:rr/gg/bb\n"
        "rgb:rrr/ggg/bbb\n"
        "rgb:rrrr/gggg/bbbb"
    },
    {
        "SIXEL_LOADER_OSC11_BG_QUERY",
        "enable OSC11 background color probing in loaders.\n"
        "Use 0 or 1. The -L suboption osc11_query (short form Qvalue)\n"
        "overrides this setting. Defaults to off, but\n"
        "img2sixel sets it to '1' when the variable is unset.\n"
        "Only effective alpha-policy=composite probes the terminal.\n"
        "When OSC11 succeeds, background colorspace is forced to srgb."
    },
    {
        "SIXEL_LOADER_OSC11_BG_QUERY_TIMEOUT_MS",
        "max wait time in milliseconds for OSC11 background color probing.\n"
        "Use 0..2147483647. The -L suboption osc11_timeout (short form\n"
        "Wvalue) overrides this setting. Defaults to 50. Invalid values\n"
        "fall back to 50."
    },
    {
        "SIXEL_ANIMATION_HIDE_CURSOR",
        "hide terminal cursor with DECTCEM during animated TTY output.\n"
        "Only the exact value '1' enables this behavior. Defaults to off,\n"
        "but img2sixel enables it when the variable is unset. The\n"
        "-z/--terminal-policy option takes precedence."
    },
    {
        "SIXEL_COLORS",
        "specify palette size (default 256). Overrides -p/--colors when set."
    },
    {
        "SIXEL_UPDATE_POLICY",
        "set the default update policy: full, delta or progressive (no suffixes).\n"
        "Invalid values keep full. Overridden by -Z/--update-policy."
    },
    {
        "SIXEL_UPDATE_DELTA_PROGRESSIVE",
        "set delta:progressive (1|0, default 0). Does not enable delta.\n"
    },
    {
        "SIXEL_UPDATE_PROGRESSIVE_STOP_THRESHOLD",
        "set progressive/delta:stop_threshold (auto|0..1e154, default auto).\n"
        "Explicit suffixes override the environment; does not enable repair.\n"
    },
    {
        "SIXEL_UPDATE_PROGRESSIVE_MAX_PASSES",
        "set progressive/delta:max_passes (0..4294967295, default 0).\n"
        "Includes the initial image; 0 disables the pass limit.\n"
    },
    {
        "SIXEL_UPDATE_PROGRESSIVE_MAX_SECONDS",
        "set progressive/delta:max_seconds (nonnegative finite, default 5).\n"
        "Time starts after the initial image; 0 disables the time limit.\n"
    },
    {
        "SIXEL_UPDATE_DELTA_THRESHOLD",
        "set delta:threshold (0..255, default 0). Does not enable delta.\n"
        "The update-policy suboption takes precedence."
    },
    {
        "SIXEL_UPDATE_DELTA_BYTE_WEIGHT",
        "set delta:byte_weight (0..10000, default 0/off).\n"
        "Does not enable delta. Explicit suboptions take precedence."
    },
    {
        "SIXEL_UPDATE_DELTA_COMPARE",
        "set delta:compare (target|query, default target).\n"
        "Query compares positional dither input; does not enable delta.\n"
        "Explicit suboptions take precedence."
    },
    {
        "SIXEL_UPDATE_DELTA_RESIDUAL",
        "set delta:residual (0|1, default 0).\n"
        "Does not enable delta. Explicit suboptions take precedence."
    },
    {
        "SIXEL_UPDATE_DELTA_THRESHOLD_METRIC",
        "set delta:threshold_metric (auto|max|rgb241, default auto).\n"
        "Does not enable delta. Explicit suboptions take precedence."
    },
    {
        "SIXEL_UPDATE_DELTA_RESIDUAL_THRESHOLD",
        "set delta:residual_threshold (0..255, default 1.5).\n"
        "Does not enable delta. Explicit suboptions take precedence."
    },
    {
        "SIXEL_UPDATE_DELTA_RESIDUAL_KEEP_THRESHOLD",
        "set delta:residual_keep_threshold (0..255, default 0).\n"
        "Does not enable delta. Explicit suboptions take precedence."
    },
    {
        "SIXEL_UPDATE_DELTA_RESIDUAL_FRAMES",
        "set delta:residual_frames (1..255, default 3).\n"
        "Does not enable delta. Explicit suboptions take precedence."
    },
    {
        "SIXEL_UPDATE_DELTA_REFRESH",
        "set delta:refresh (0..10000 frames, default 0/off).\n"
        "Does not enable delta. Experimental staggered T0 re-evaluation."
    },
    {
        "SIXEL_UPDATE_DELTA_REFRESH_MASK",
        "set delta:refresh_mask (bluenoise|horizontal8, default bluenoise).\n"
        "Does not enable refresh or delta. Explicit suboptions take precedence."
    },
    {
        "SIXEL_UPDATE_DELTA_REFRESH_FLOOR",
        "set delta:refresh_floor (0..255, default 0).\n"
        "Small-error keep floor; does not enable refresh or delta."
    },
    {
        "SIXEL_UPDATE_DELTA_REFRESH_CURVE",
        "set delta:refresh_curve (0 uniform, 1 inverse, 2 inverse square).\n"
        "Default 0; does not enable refresh or delta."
    },
    {
        "SIXEL_UPDATE_DELTA_REFRESH_SPATIAL",
        "set delta:refresh_spatial (0 off, 1/2 low band, 3/4 low and middle).\n"
        "Default 0. A nonzero value supplies omitted J1:L4:A1. "
        "J0 disables refresh."
    },
    {
        "SIXEL_UPDATE_DELTA_ERROR",
        "set delta:error (diffuse or skip, default diffuse).\n"
        "Does not enable delta. The update-policy suboption takes precedence."
    },
    {
        "SIXEL_PRECISION_POLICY",
        "precision policy: auto, 8bit or float32. The -./--precision-policy\n"
        "option takes precedence."
    },
    {
        "SIXEL_DECODER_INPUT_COLORSPACE",
        "sixel2png RGB interpretation: srgb, display-p3, a98-rgb, "
        "dci-p3, icc.\n"
        "Overridden by -T. Encoder PNG profiles follow named or ICC -U "
        "choices; otherwise sRGB."
    },
    {
        "SIXEL_DEQUANTIZE_LSO_VARIANT",
        "sixel2png default for -d lso_undither:variant. Accepts fs or\n"
        "light. The decoder suboption takes precedence."
    },
    {
        "SIXEL_DEQUANTIZE_SELECTIVE_BLUR_THRESHOLD",
        "sixel2png default for -d selective_blur:threshold. Accepts\n"
        "0..441. The decoder suboption takes precedence."
    },
    {
        "SIXEL_DITHER_SCAN",
        "default diffusion scan order. Accepts auto, serpentine, or raster.\n"
        "Overridden by the scan suboption."
    },
    {
        "SIXEL_DITHER_LSO2_GAIN",
        "default lso2 GPU gain: standard or small-error.\n"
        "Overridden by -d lso2:gain=VALUE."
    },
    {
        "SIXEL_DITHER_SIERRA_VARIANT",
        "default Sierra family variant. Accepts 1, 2, or 3.\n"
        "Overridden by -d sierra:variant=LEVEL."
    },
    {
        "SIXEL_PLANNER_RESIZE_PRECISION_MODE",
        "force the resize precision planner. Accepts 1 (preserve integer\n"
        "buffers), 2 (linear float workspace), or 3 (float32 working\n"
        "colorspace). Defaults follow precision and working-colorspace\n"
        "choices. Overridden by -j *:resize_precision=VALUE (:RVALUE)."
    },
    {
        "SIXEL_DECODER_THREADING_POLICY",
        "decoder mode: lazy, balanced, or greedy. The decoder base wins."
    },
    {
        "SIXEL_DECODER_THREADING_GLOBAL_BUDGET",
        "decoder budget: positive integer or all. Object budget wins over\n"
        "sixel_set_decoder_threads(), then this environment default."
    },
    {
        "SIXEL_ENCODER_THREADING_POLICY",
        "spending mode: lazy, balanced, or greedy. Suboptions are not\n"
        "accepted here; use the SIXEL_ENCODER_THREADING_* variables below.\n"
        "Empty/unset selects balanced. The -= base takes precedence."
    },
    {
        "SIXEL_ENCODER_THREADING_GLOBAL_BUDGET",
        "positive total thread budget or all (case-insensitive).\n"
        "Converter default: all; library default: min(4, performance CPUs).\n"
        "Precedence: -= *:global_budget=COUNT|all (:Ball), then the API."
    },
    {
        "SIXEL_ENCODER_THREADING_LOAD",
        "default for -= *:load. Accepts serial or ahead."
    },
    {
        "SIXEL_ENCODER_THREADING_LOAD_DEPTH",
        "default for -= *:load_depth. Accepts 1..16."
    },
    {
        "SIXEL_ENCODER_THREADING_PREPARE",
        "default for -= *:prepare. Accepts serial or ahead."
    },
    {
        "SIXEL_ENCODER_THREADING_PALETTE",
        "default for -= *:palette. Accepts frame|latest|auto; latest reuses "
        "completed CPU animation palettes."
    },
    {
        "SIXEL_ENCODER_THREADING_DITHER",
        "default for -= *:dither. Accepts positive integers."
    },
    {
        "SIXEL_ENCODER_THREADING_ENCODE",
        "default for -= *:encode. Accepts positive integers."
    },
    {
        "SIXEL_ENCODER_THREADING_PREPARE_WORKERS",
        "default for -= *:prepare_workers. Accepts positive integers."
    },
    {
        "SIXEL_ENCODER_THREADING_PIN",
        "default for -= *:pin. Accepts 0 or 1; dither workers default to\n"
        "1 and FHEDT workers to 0."
    },
    {
        "SIXEL_ENCODER_THREADING_DECODE",
        "default for -= *:decode when img2sixel decodes SIXEL input.\n"
        "Accepts positive integers."
    },
    {
        "SIXEL_SAMPLING_POLICY",
        "select pixels used for palette construction. Accepts auto,\n"
        "full-frame, or adaptive-grid. The -4/--sampling-policy option\n"
        "takes precedence."
    },
    {
        "SIXEL_SAMPLING_SOLID",
        "default for -4 *:solid. Accepts on or off. The command-line\n"
        "suboption takes precedence."
    },
    {
        "SIXEL_BINNING_POLICY",
        "select how sampled colors become weighted quantizer input. Accepts\n"
        "auto, none, exact, hard, or soft. The -5/--binning-policy option\n"
        "takes precedence."
    },
    {
        "SIXEL_BINNING_RANGE_STRENGTH",
        "set the spare-address fraction for automatic range binning,\n"
        "an integer from 0 through 100 (default 100). The -5 auto:strength\n"
        "suboption takes precedence."
    },

    {
        "SIXEL_DITHER_PARALLEL_BAND_WIDTH",
        "override the band height assigned to each dither worker.\n"
        "Values are rounded to a multiple of six scanlines. The -d\n"
        "suboption band_width (short form BVALUE) takes precedence."
    },
    {
        "SIXEL_DITHER_DEADZONE",
        "discard byte RGB corrections with Euclidean length below D.\n"
        "Default 5; 0 disables; accepts nonnegative finite decimals.\n"
        "The -d deadzone suboption (short form DVALUE) takes precedence.\n"
        "Applies to auto, fs, atkinson, jajuni, stucki, burkes and sierra."
    },
    {
        "SIXEL_DITHER_PERTURB",
        "set paired FS weight perturbation, 0.0-1.0 (default 0.0).\n"
        "The -d suboption perturb (short form UVALUE) takes precedence.\n"
        "Other methods ignore this setting; auto uses it only for fs."
    },
    {
        "SIXEL_DITHER_PERTURB_SEED",
        "set the signed 32-bit FS position-hash seed (default 0).\n"
        "The -d suboption perturb_seed (short form RVALUE) takes precedence."
    },
    {
        "SIXEL_DITHER_PARALLEL_BAND_OVERWRAP",
        "set overlap between adjacent dither bands to smooth seams. Accepts\n"
        "non-negative integers. The -d suboption band_overwrap (short form\n"
        "OVALUE) takes precedence."
    },
    {
        "SIXEL_DITHER_BLUENOISE_STRENGTH",
        "scale bluenoise ordered dither strength when -d bluenoise is set.\n"
        "Numeric amplitude; unset selects palette-size auto (256 colors: 0.055)."
    },
    {
        "SIXEL_DITHER_BLUENOISE_GRADIENT_FACTOR",
        "set gradient attenuation gamma when -d bluenoise is set.\n"
        "Values <= 0 disable gradient modulation."
    },
    {
        "SIXEL_DITHER_A_DITHER_STRENGTH",
        "override positional a_dither strength. The -d a_dither\n"
        "suboption strength (short form TVALUE) takes precedence.\n"
        "Unset selects palette-size auto (256 colors: 0.150)."
    },
    {
        "SIXEL_DITHER_X_DITHER_STRENGTH",
        "override positional x_dither strength. The -d x_dither\n"
        "suboption strength (short form TVALUE) takes precedence.\n"
        "Unset selects palette-size auto (256 colors: 0.100)."
    },
    {
        "SIXEL_DITHER_BLUENOISE_PHASE",
        "phase offset for bluenoise tiles when -d bluenoise is set.\n"
        "Format is \"ox,oy\" with signed integers; defaults to 0,0."
    },
    {
        "SIXEL_DITHER_BLUENOISE_SEED",
        "seed used to derive a bluenoise phase when -d bluenoise is set and\n"
        "SIXEL_DITHER_BLUENOISE_PHASE is unset."
    },
    {
        "SIXEL_DITHER_BLUENOISE_CHANNEL",
        "choose bluenoise channel mode when -d bluenoise is set.\n"
        "Accepts mono (shared) or rgb (independent) samples; defaults mono."
    },
    {
        "SIXEL_DITHER_BLUENOISE_SIZE",
        "bluenoise tile size when -d bluenoise is set. Only 64 is embedded,\n"
        "other values fall back to 64."
    },
    {
        "SIXEL_SCALE_PARALLEL_MIN_BYTES",
        "delay parallel resize until the frame exceeds this byte threshold.\n"
        "Default 0 keeps eager threading. Overridden by\n"
        "-j *:scale_min_bytes=BYTES (:BBYTES)."
    },
    {
        "SIXEL_PARALLEL_FACTOR",
        "override the row span assigned to each resize worker. Accepts\n"
        "positive integers. Overridden by\n"
        "-j *:parallel_factor=ROWS (:FROWS)."
    },
    {
        "SIXEL_SAMPLE_PARALLEL_MIN_PIXELS",
        "defer adaptive-grid sampling fan-out until the clipped source\n"
        "reaches this pixel count. Defaults to 524288. Overridden by\n"
        "-j *:sample_min=PIXELS (:SPIXELS)."
    },
    {
        "SIXEL_COLORSPACE_PARALLEL_MIN_PIXELS",
        "Defer RGBFLOAT32 colorspace fan-out until the frame reaches this\n"
        "pixel count. Defaults to 65537 so tiny frames stay\n"
        "single-threaded unless overridden. Overridden by\n"
        "-j *:colorspace_min=PIXELS (:CPIXELS)."
    },
    {
        "SIXEL_PARALLEL_SKEW",
        "bias parallel decode spans by +/-20 percent so trailing workers\n"
        "take a larger share. Defaults to 0 (balanced). Overridden by\n"
        "sixel2png -j *:parallel_skew=VALUE (:KVALUE)."
    },
    {
        "SIXEL_SIMD_LEVEL",
        "force SIMD selection. Accepts auto, none/scalar, sse2, avx, avx2,\n"
        "neon, dotprod, or i8mm. Overridden by the -j runtime policy base."
    },
    {
        "SIXEL_THUMBNAILER_HINT_SIZE",
        "adjust the thumbnail target size used by loader helpers. Accepts\n"
        "positive integers. The -L suboption thumbnail_size (short form\n"
        "Zvalue) overrides both this setting and resize-derived hints.\n"
        "Defaults to the built-in hint."
    },
    {
        "SIXEL_LOADER_PRIORITY_LIST",
        "Override default loader search order. Accepts the same comma\n"
        "separated names as -L. Ignored when -L/--loaders is provided."
    },
    {
        "SIXEL_LOADER_BACKGROUND_COLORSPACE",
        "set how loader background colors are interpreted during alpha\n"
        "composition. Accepts srgb (default) or srgb-linear.\n"
        "Ignored when background color comes from OSC11 query."
    },
    {
        "SIXEL_BACKGROUND_POLICY",
        "choose background priority for builtin PNG/APNG/GIF composition.\n"
        "file_first (default) prefers file background over -B, environment,\n"
        "or OSC 11. explicit_first prefers those external sources.\n"
        "Invalid or empty values fall back to file_first.\n"
        "-N/--background-policy takes precedence unless an explicit loader\n"
        "background_policy suboption is present."
    },
    {
        "SIXEL_ALPHA_POLICY",
        "control source alpha and omitted SIXEL pixel handling.\n"
        "The values and semantics are identical to -A/--alpha-policy.\n"
        "The default is auto."
    },
    {
        "SIXEL_LOADER_ORIENTATION",
        "default EXIF orientation handling for libjpeg/libpng/libwebp/\n"
        "builtin loaders.\n"
        "Accepts only 0/1. Defaults to 1."
    },
    {
        "SIXEL_LOADER_LIBJPEG_ORIENTATION",
        "override EXIF orientation handling for libjpeg loader only.\n"
        "Accepts only 0/1. Overrides SIXEL_LOADER_ORIENTATION."
    },
    {
        "SIXEL_LOADER_LIBPNG_ORIENTATION",
        "override EXIF orientation handling for libpng loader only.\n"
        "Accepts only 0/1. Overrides SIXEL_LOADER_ORIENTATION."
    },
    {
        "SIXEL_LOADER_LIBWEBP_ORIENTATION",
        "override EXIF orientation handling for libwebp loader only.\n"
        "Accepts only 0/1. Overrides SIXEL_LOADER_ORIENTATION."
    },
    {
        "SIXEL_LOADER_BUILTIN_ORIENTATION",
        "override EXIF orientation handling for builtin loader only.\n"
        "Accepts only 0/1. Overrides SIXEL_LOADER_ORIENTATION."
    },
    {
        "SIXEL_LOADER_COREGRAPHICS_ORIENTATION",
        "override orientation handling for coregraphics loader only.\n"
        "Accepts only 0/1. Overrides SIXEL_LOADER_ORIENTATION."
    },
    {
        "SIXEL_LOADER_COREGRAPHICS_CACHE_MAX_BYTES",
        "set total memory cap in bytes for CoreGraphics frame replay cache.\n"
        "Unset defaults to 67108864 (64 MiB). Set 0 to disable cache.\n"
        "Invalid values are rejected."
    },
    {
        "SIXEL_LOADER_ANIMATION_START_FRAME_NO",
        "set the animation start frame index used by supported loaders.\n"
        "0 or positive values are absolute indexes. Negative values count\n"
        "from the end (-1 is the last frame). Out-of-range indexes fail.\n"
        "Applied only on the first loop; later loops decode from frame 0."
    },
    {
        "SIXEL_LOADER_LIBWEBP_MAX_OUTPUT_FRAMES",
        "cap the total number of frames emitted by libwebp animation decode.\n"
        "Accepts positive integers; invalid or unset values use the built-in\n"
        "safety limit."
    },
    {
        "SIXEL_LOADER_CMS_RENDERING_INTENT",
        "set the loader CMS rendering-intent fallback order. Accepts\n"
        "comma-separated values from\n"
        "`perceptual`, `relative` (`relative_colorimetric`),\n"
        "`saturation`, and `absolute` (`absolute_colorimetric`).\n"
        "Append `!` to disable default fallback intents. Override with\n"
        "-Lloader:cms_intent=INTENT[+INTENT][!] or :Rvalue. If cms_intent\n"
        "is the final suboption, append a second `!` to also disable loader\n"
        "fallbacks."
    },
    {
        "SIXEL_LOADER_CMS_ENGINE",
        "select default loader CMS backend. Accepts none, auto, builtin,\n"
        "lcms2, or colorsync. auto prefers lcms2, then ColorSync (macOS),\n"
        "then builtin. Default: auto. Overridden by -#/--cms-engine."
    },
    {
        "SIXEL_LOADER_BUILTIN_CMS_ENGINE",
        "override CMS backend for builtin loader conversion.\n"
        "Overrides SIXEL_LOADER_CMS_ENGINE."
    },
    {
        "SIXEL_LOADER_BUILTIN_BMP_INFO40_MODE",
        "override builtin BMP info40 ambiguity mode. Accepts auto,\n"
        "windows, or os2. auto keeps Windows behavior unless the tuple\n"
        "matches an OS/2-only compression pattern."
    },
    {
        "SIXEL_LOADER_LIBPNG_CMS_ENGINE",
        "override CMS backend for libpng loader conversion.\n"
        "Overrides SIXEL_LOADER_CMS_ENGINE."
    },
    {
        "SIXEL_LOADER_LIBPNG_CHRM_ARITHMETIC",
        "select libpng cHRM matrix arithmetic: auto, double, or 512bit.\n"
        "Default auto uses double except for small matrix denominators.\n"
        "512bit rounds the supported rational transform to float32.\n"
        "This does not select an ICC backend or change metadata priority.\n"
        "Invalid/empty values retain auto; -Llibpng:chrm_arithmetic wins."
    },
    {
        "SIXEL_LOADER_LIBPNG_USE_TRNS_KEYCOLOR",
        "control PNG/APNG tRNS+alpha keycolor transparency path for builtin/libpng.\n"
        "Accepts only 0/1. Unset and 1 enable (default); 0 disables."
    },
    {
        "SIXEL_LOADER_LIBRSVG_ALLOW_RELATIVE_RESOURCES",
        "allow librsvg file-path decode so local relative external assets\n"
        "can resolve. Accepts only 0/1; 1 enables file-path mode."
    },
    {
        "SIXEL_LOADER_LIBRSVG_ALLOW_STDIN_SVGZ",
        "allow librsvg to decode gzip-compressed SVG from stdin/pipe by\n"
        "spooling input to a temporary .svgz file first. Accepts only 0/1."
    },
    {
        "SIXEL_LOADER_LIBJPEG_CMS_ENGINE",
        "override CMS backend for libjpeg loader conversion.\n"
        "Overrides SIXEL_LOADER_CMS_ENGINE."
    },
    {
        "SIXEL_LOADER_LIBWEBP_CMS_ENGINE",
        "override CMS backend for libwebp loader conversion.\n"
        "Overrides SIXEL_LOADER_CMS_ENGINE."
    },
    {
        "SIXEL_LOADER_LIBTIFF_CMS_ENGINE",
        "override CMS backend for libtiff loader conversion.\n"
        "Overrides SIXEL_LOADER_CMS_ENGINE."
    },
    {
        "SIXEL_LOADER_CMS_COLORSYNC_NATIVE_GAMMA",
        "keep original pure-gamma curve tags for native ColorSync input\n"
        "conversion to linear RGB when set to 1. Default: 0 (use equivalent\n"
        "para3 curves). Unset/empty use 0; only 0 and 1 are valid. Invalid\n"
        "values fail that CMS conversion before changing source pixels.\n"
        "The separate identity-blue sample/matrix permutation remains active.\n"
        "Environment-only compatibility setting; no dedicated CLI flag."
    },
    {
        "SIXEL_FRAME_YCBCR_CHROMA",
        "set packed 4:2:2 frame API chroma reconstruction to linear\n"
        "(default) or nearest. Read when creating the stream definition."
    },
    {
        "SIXEL_LOADER_CMS_TARGET_COLORSPACE",
        "set loader CMS output colorspace after loader-side CMS conversion.\n"
        "Accepts srgb, srgb-linear, lab-d65, oklab, or din99d.\n"
        "Default is srgb-linear."
    },
    {
        "SIXEL_LOADER_HDR_FALLBACK_PROFILE",
        "set builtin HDR source-profile fallback when GAMMA/PRIMARIES are\n"
        "missing or unusable. Accepts srgb-linear (default) or srgb.\n"
        "Header-derived metadata takes precedence. Override with\n"
        "-Lloader:hdr_fallback_profile=PROFILE or :Fvalue."
    },
    {
        "SIXEL_LOADER_HDR_EXPOSURE_EV",
        "apply HDR exposure in EV stops on builtin HDR decode path before\n"
        "quantization. Positive brightens, negative darkens. Default 0.\n"
        "Override with -Lloader:hdr_exposure=EV or :Xvalue."
    },
    {
        "SIXEL_LOADER_HDR_USE_HEADER_EXPOSURE",
        "control whether builtin HDR applies Radiance EXPOSURE metadata.\n"
        "Accepts only 0/1; unset, empty, or invalid uses the default 1.\n"
        "Override with -Lloader:hdr_header_exposure=0|1 or :U0/:U1."
    },
    {
        "SIXEL_LOADER_HDR_SOURCE",
        "PNG HDR source; use loader hdr_source.\n"
        "Backend-specific names precede shared names; CLI takes priority."
    },
    {
        "SIXEL_LOADER_HDR_REFERENCE_WHITE",
        "PNG HDR reference white; use loader hdr_reference_white.\n"
        "Backend-specific names precede shared names; CLI takes priority."
    },
    {
        "SIXEL_LOADER_HDR_PEAK_LUMINANCE",
        "PNG HDR peak luminance; use loader hdr_peak_luminance.\n"
        "Backend-specific names precede shared names; CLI takes priority."
    },
    {
        "SIXEL_LOADER_BUILTIN_HDR_SOURCE",
        "PNG HDR source; use loader hdr_source.\n"
        "Backend-specific names precede shared names; CLI takes priority."
    },
    {
        "SIXEL_LOADER_BUILTIN_HDR_REFERENCE_WHITE",
        "PNG HDR reference white; use loader hdr_reference_white.\n"
        "Backend-specific names precede shared names; CLI takes priority."
    },
    {
        "SIXEL_LOADER_BUILTIN_HDR_PEAK_LUMINANCE",
        "PNG HDR peak luminance; use loader hdr_peak_luminance.\n"
        "Backend-specific names precede shared names; CLI takes priority."
    },
    {
        "SIXEL_LOADER_LIBPNG_HDR_SOURCE",
        "PNG HDR source; use loader hdr_source.\n"
        "Backend-specific names precede shared names; CLI takes priority."
    },
    {
        "SIXEL_LOADER_LIBPNG_HDR_REFERENCE_WHITE",
        "PNG HDR reference white; use loader hdr_reference_white.\n"
        "Backend-specific names precede shared names; CLI takes priority."
    },
    {
        "SIXEL_LOADER_LIBPNG_HDR_PEAK_LUMINANCE",
        "PNG HDR peak luminance; use loader hdr_peak_luminance.\n"
        "Backend-specific names precede shared names; CLI takes priority."
    },
    {
        "SIXEL_LOADER_CMS_BPC",
        "enable relative black-point compensation with 1 (default 0).\n"
        "Use -Lloader:cms_bpc=0|1 or :L0/:L1; intent order is unchanged."
    },
    {
        "SIXEL_LOADER_HDR_TONEMAP",
        "apply HDR rendering: auto (default), none, or reinhard.\n"
        "Auto compresses PQ/HLG PNG, preserving Radiance light. Override with\n"
        "-Lloader:hdr_tonemap=MODE or :Hvalue."
    },
    {
        "SIXEL_LOADER_PREFER_8BIT",
        "when set to 1, keep loader CMS output in RGB888 instead of\n"
        "float32 target colorspaces."
    },
    {
        "SIXEL_LOADER_PNM_ALLOW_TRUNCATED_ASCII",
        "compatibility toggle for builtin PNM ASCII raster parsing.\n"
        "Set to 1 to accept truncated ASCII rasters and fill missing\n"
        "samples with legacy defaults. Unset keeps strict EOF errors."
    },
    {
        "SIXEL_LOADER_PAM_ALLOW_DUPLICATE_REQUIRED_KEYS",
        "compatibility toggle for duplicate PAM required keys in P7.\n"
        "Set to 1 to allow duplicate WIDTH/HEIGHT/DEPTH/MAXVAL and use\n"
        "the last value. Unset rejects duplicates."
    },
    {
        "SIXEL_LOADER_PNM_ALLOW_TRAILING_DATA",
        "compatibility toggle for trailing data after decoded PNM raster.\n"
        "Set to 1 to allow trailing bytes/comments after pixel data.\n"
        "Unset rejects trailing raster data in strict mode."
    },
    {
        "SIXEL_LOADER_PAM_ALLOW_ENDHDR_TRAILING_TOKENS",
        "compatibility toggle for trailing tokens on PAM ENDHDR line.\n"
        "Set to 1 to allow extra tokens after ENDHDR in P7 headers.\n"
        "Unset rejects unexpected tokens after ENDHDR."
    },
    {
        "SIXEL_LOADER_PAM_ALLOW_LARGE_HEADER",
        "compatibility toggle for oversized PAM headers in P7.\n"
        "Set to 1 to allow headers larger than 64KiB or 1024 lines.\n"
        "Unset rejects oversized PAM headers in strict mode."
    },
    {
        "SIXEL_CMS_RENDERING_INTENT",
        "legacy alias for SIXEL_LOADER_CMS_RENDERING_INTENT. Used only when\n"
        "SIXEL_LOADER_CMS_RENDERING_INTENT is unset."
    },
    {
        "SIXEL_LOADER_WIC_ICO_MINSIZE",
        "default minimum edge size used by wic:ico_minsize when no\n"
        "suboption is provided. Accepts positive integers."
    },
    {
        "SIXEL_LODER_WIC_ICO_MINSIZE",
        "legacy alias for SIXEL_LOADER_WIC_ICO_MINSIZE."
    },
    {
        "SIXEL_PALETTE_SAMPLE_TARGET",
        "request a specific sample count for palette estimation. Positive\n"
        "integers override automatic sizing; -Q :sample_target takes\n"
        "precedence."
    },
    {
        "SIXEL_PALETTE_COVER",
        "select palette coverage anchoring: off, corners, faces, edges,\n"
        "all, or auto. The default is auto."
    },
    {
        "SIXEL_PALETTE_COVER_GROW",
        "allow coverage anchors to exceed the requested palette size.\n"
        "Accepts only 0/1. The default 0 keeps the size fixed."
    },
    {
        "SIXEL_PALETTE_COVER_MODE",
        "choose soft image-color anchors or hard RGB-lattice anchors.\n"
        "Accepts soft (default) or hard."
    },
    {
        "SIXEL_PALETTE_FINAL_MERGE",
        "select the final palette merge: auto, none, or ward.\n"
        "Overridden by -F/--merge-policy."
    },
    {
        "SIXEL_PALETTE_OVERSPLIT_FACTOR",
        "Scale provisional palette size before the final merge. Accepts\n"
        "1.0-3.0, default 1.81."
    },
    {
        "SIXEL_PALETTE_FINAL_MERGE_ADDITIONAL_LLOYD_ITER_COUNT",
        "Repeat Lloyd refinement after the final merge. Accepts 0-30.\n"
        "Default is 3."
    },
    {
        "SIXEL_PALETTE_HECKBERT_CUT",
        "Heckbert cut: sse (default) or median; -Q heckbert:cut overrides."
    },
    {
        "SIXEL_PALETTE_HECKBERT_ORDER",
        "Heckbert box order: sse (default) or population; -Q order overrides."
    },
    {
        "SIXEL_PALETTE_HECKBERT_WEIGHTS",
        "Heckbert native ratios: auto (default) or positive finite L/A/B;\n"
        "-Q heckbert:weights overrides; common multipliers cancel."
    },
    {
        "SIXEL_PALETTE_HECKBERT_PROFILE",
        "select the Heckbert preset: compat, speed, or quality.\n"
        "Overridden by -Q heckbert:profile=NAME."
    },
    {
        "SIXEL_PALETTE_KMEANS_ITER_COUNT_MAX",
        "Cap Lloyd passes in the primary k-means solver. Accepts 1-100,\n"
        "default 20."
    },
    {
        "SIXEL_PALETTE_KMEANS_THRESHOLD",
        "Break condition for k-means refinement (0.0-0.5, default 0.125)."
    },
    {
        "SIXEL_PALETTE_KMEANS_BACKEND",
        "k-means iteration backend: cpu (default), gpu or auto.\n"
        "Requires -Gauto (CPU fallback) or -Gforce (error if unsupported)."
    },
    {
        "SIXEL_PALETTE_KMEANS_INITTYPE",
        "choose k-means seed selection: auto, pca, or none (default auto)."
    },
    {
        "SIXEL_PALETTE_KMEANS_BINBITS",
        "k-means histogram bits per channel (4-8, default 6)."
    },
    {
        "SIXEL_PALETTE_KMEANS_MAPPING",
        "k-means histogram mapping space: uniform or srgb (default\n"
        "uniform)."
    },
    {
        "SIXEL_PALETTE_KMEANS_SOFTDIST",
        "k-means soft-binning kernel. Currently supports trilinear."
    },
    {
        "SIXEL_PALETTE_KMEANS_FEEDBACK",
        "k-means residual histogram feedback switch: 0 or 1\n"
        "(default 0)."
    },
    {
        "SIXEL_PALETTE_KMEANS_PRUNE",
        "k-means pruning policy: auto, none, hamerly, elkan,\n"
        "or yinyang.\n"
        "Default auto maps to hamerly."
    },
    {
        "SIXEL_PALETTE_KMEANS_SEED",
        "default uint32 random seed for k-means (0-4294967295).\n"
        "when set, runs become reproducible."
    },
    {
        "SIXEL_PALETTE_KMEANS_RESTARTS",
        "k-means restart count (1-32, default 1)."
    },
    {
        "SIXEL_PALETTE_KMEANS_ITER",
        "force k-means Lloyd iteration cap (1-100).\n"
        "takes precedence over SIXEL_PALETTE_KMEANS_ITER_COUNT_MAX."
    },
    {
        "SIXEL_PALETTE_KMEANS_MINITER",
        "set k-means minimum Lloyd iterations (0 or 1-100,\n"
        "default 0)."
    },
    {
        "SIXEL_PALETTE_KMEANS_POLISH_ITER",
        "add post-pass k-means Lloyd refinements (0 or 1-16,\n"
        "default 0)."
    },
    {
        "SIXEL_PALETTE_KMEANS_FEEDBACK_SLOTS",
        "number of weak clusters moved per feedback step (1-16,\n"
        "default 1)."
    },
    {
        "SIXEL_PALETTE_KMEANS_FEEDBACK_INTERVAL",
        "feedback cadence in Lloyd iterations (1-64, default 1)."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_ALGO",
        "default k-medoids solver when -Q medoids omits :algo.\n"
        "Accepts auto, pam, sample, random, or bandit."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_SEED",
        "default uint32 random seed for k-medoids stochastic paths.\n"
        "Accepts 0-4294967295."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_ITER",
        "override k-medoids PAM iteration cap. Accepts 1-64."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_SAMPLE",
        "override k-medoids sample candidate hint.\n"
        "Accepts 0 or 64-1048576."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_CLARA_TRIALS",
        "override CLARA trial count. Accepts 1-32."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_CLARA_SAMPLE",
        "override CLARA sample size. Accepts 0 or 64-1048576."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_CLARANS_LOCAL",
        "override CLARANS local-search count. Accepts 1-32."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_CLARANS_NEIGHBORS",
        "override CLARANS neighbor budget. Accepts 0 or 1-5000000."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_BANDIT_ITER",
        "override BanditPAM iteration cap. Accepts 1-64."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_BANDIT_CANDIDATES",
        "override BanditPAM candidate budget. Accepts 8-4096."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_BANDIT_BATCH",
        "override BanditPAM mini-batch size. Accepts 8-4096."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_HISTBITS",
        "histogram bits per channel for medoids preprocessing.\n"
        "Accepts 3-6, default 5."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_POINT_BUDGET",
        "override medoids candidate point cap. Accepts 64-16384.\n"
        "When SIXEL_PALETTE_KMEDOIDS_SAMPLE is also set, the solver uses\n"
        "min(sample, point_budget)."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_RARE_KEEP",
        "reserve low-frequency histogram bins before mass pruning.\n"
        "Accepts 0-1024, default 64."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_PRUNE_MASS",
        "retain cumulative histogram mass before medoids solve.\n"
        "Accepts 0.900-1.000, default 0.995."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_AUCTION",
        "enable capacity-aware auction reassignment in medoids.\n"
        "Accepts 0 or 1, default 0."
    },
    {
        "SIXEL_PALETTE_KMEDOIDS_AUCTION_SHORTLIST",
        "set auction shortlist width per point in medoids.\n"
        "Accepts 2-8, default 4."
    },
    {
        "SIXEL_PALETTE_KCENTER_ALGO",
        "default k-center strategy when -Q center omits :algo.\n"
        "Accepts auto, fft, swap, or hybrid."
    },
    {
        "SIXEL_PALETTE_KCENTER_PROFILE",
        "default k-center preset when -Q center omits :profile.\n"
        "Accepts legacy, speed, balance, or quality."
    },
    {
        "SIXEL_PALETTE_KCENTER_SEED",
        "default uint32 random seed for k-center stochastic paths.\n"
        "Accepts 0-4294967295."
    },
    {
        "SIXEL_PALETTE_KCENTER_AUTO_POLICY",
        "default k-center auto algorithm policy.\n"
        "Accepts legacy or adaptive."
    },
    {
        "SIXEL_PALETTE_KCENTER_AUTO_FFT_THRESHOLD",
        "adaptive auto split threshold for selecting fft vs hybrid.\n"
        "Accepts 256-65536, default 2048."
    },
    {
        "SIXEL_PALETTE_KCENTER_SPACE_POLICY",
        "bias adaptive auto decisions for perceptual working spaces.\n"
        "Accepts legacy or perceptual."
    },
    {
        "SIXEL_PALETTE_KCENTER_CANDIDATE_POLICY",
        "default candidate collector for k-center preprocessing.\n"
        "Accepts legacy or hybrid."
    },
    {
        "SIXEL_PALETTE_KCENTER_RESTARTS",
        "k-center restart count (1-32, default 1)."
    },
    {
        "SIXEL_PALETTE_KCENTER_INIT_SEEDS",
        "number of initial-center trials per restart in k-center.\n"
        "Accepts 1-8, default 1."
    },
    {
        "SIXEL_PALETTE_KCENTER_ITER",
        "k-center swap iteration cap (1-64, default 16)."
    },
    {
        "SIXEL_PALETTE_KCENTER_HISTBITS",
        "histogram bits per channel for k-center preprocessing.\n"
        "Accepts 3-6, default 5."
    },
    {
        "SIXEL_PALETTE_KCENTER_POINT_BUDGET",
        "override k-center candidate point cap.\n"
        "Accepts 0 or 64-16384. 0 keeps the internal auto budget."
    },
    {
        "SIXEL_PALETTE_KCENTER_RARE_KEEP",
        "preserve low-frequency bins after k-center mass pruning.\n"
        "Accepts 0 or 1-2048, default 0."
    },
    {
        "SIXEL_PALETTE_KCENTER_PRUNE_MASS",
        "retain cumulative histogram mass before k-center solve.\n"
        "Accepts 0.900-1.000, default 0.995."
    },
    {
        "SIXEL_PALETTE_KCENTER_BUDGET_POLICY",
        "choose auto budget policy for k-center candidate selection.\n"
        "Accepts legacy or adaptive."
    },
    {
        "SIXEL_PALETTE_KCENTER_BUDGET_SCALE",
        "scale auto-selected k-center point budget.\n"
        "Accepts 0.25-4.00, default 1.0."
    },
    {
        "SIXEL_PALETTE_KCENTER_SWAP_TOPK",
        "evaluate up to this many farthest-point swap candidates per\n"
        "iteration in k-center. Accepts 1-16, default 1."
    },
    {
        "SIXEL_PALETTE_KCENTER_SWAP_UPDATE",
        "choose k-center swap update path.\n"
        "Accepts full or incremental."
    },
    {
        "SIXEL_PALETTE_KCENTER_SWAP_PATIENCE",
        "stop k-center swap loop after N non-improving iterations.\n"
        "Accepts 0 or 1-8, default 0."
    },
    {
        "SIXEL_PALETTE_KCENTER_SWAP_MIN_GAIN",
        "minimum radius gain required to accept a k-center swap.\n"
        "Accepts 0.0-8.0, default 0.0."
    },
    {
        "SIXEL_DITHER_CLAMP_POLICY",
        "Dither feedback policy: auto, soft, hard, none. Default auto\n"
        "selects soft; does not affect CMS or colorspace conversion."
    },
    {
        "SIXEL_DITHER_CLAMP_THRESHOLD",
        "Soft dither feedback headroom boundary, 1.0-16.0."
    },
    {
        "SIXEL_PALETTE_SNAP_POLICY",
        "Control palette snap target search. Accepts 'reversible' for\n"
        "legacy fixed points or 'nearest'/'auto' for nearby fixed points\n"
        "in the working colorspace."
    },
    {
        "SIXEL_PALETTE_SNAP_TIMING_POLICY",
        "Decide when snaps run: 'once', 'polish', 'merge', 'resolve', or\n"
        "'all'. Named wide-gamut output also accepts sample/seed/\n"
        "iteration/premerge/merge-iteration/apply. Default: 'once'."
    },
    {
        "SIXEL_PALETTE_SNAP_GRID",
        "Destination candidate computation: auto, direct, table, cache or full."
    },
    {
        "SIXEL_PALETTE_SNAP_APPROACH_RATE",
        "Blend factor (0.0-1.0) toward the snap target; 1.0 snaps fully,\n"
        "lower values ease toward the target."
    },
    {
        "SIXEL_PALETTE_SNAP_CHANNEL_FACTOR_L",
        "Weight L* relative to a/b* when snapping in Lab-family\n"
        "colorspaces. Accepts 0.0-1.0, default 0.85."
    },
    {
        "SIXEL_PALETTE_CHANNEL_FACTOR_L",
        "emphasise L* weight in Lab-family distances before snapping\n"
        "(0.0-1.0)."
    },
    {
        "SIXEL_PALETTE_MERGE_CHANNEL_FACTOR_L",
        "emphasise L* weight during final merge distances independently of\n"
        "snap tuning (0.0-1.0)."
    },
    {
        "SIXEL_DITHER_LOOKUP_POLICY",
        "select palette lookup policy (auto, 5bit, 6bit, none, certlut,\n"
        "eytzinger, fhedt, vptree, delaunay, blockcull, gridlut, ordered,\n"
        "rbc, or mahalanobis; "
        "default is auto)."
    },
    {
        "SIXEL_GPU_POLICY",
        "set default upper-level GPU accelerator policy. Accepts off, auto,\n"
        "offload, or force. Invalid values keep the built-in default off.\n"
        "Overridden by -G/--gpu-policy. Gates GPU k-means and accelerates\n"
        "eligible RGB8 palette application."
    },
    {
        "SIXEL_GPU_PALETTE_THRESHOLD",
        "set the positional palette-apply cutoff for --gpu-policy=auto.\n"
        "Invalid values keep the built-in default 262144. The -G\n"
        "palette_threshold suboption (short form PPIXELS) takes precedence."
    },
    {
        "SIXEL_GPU_BODY_THRESHOLD",
        "set the GPU SIXEL body-spelling cutoff for --gpu-policy=auto.\n"
        "Invalid values keep the built-in default 262144. The -G\n"
        "body_threshold suboption (short form BPIXELS) takes precedence."
    },
    {
        "SIXEL_GPU_DEQUANT_THRESHOLD",
        "set the minimum pixel count for GPU dequant auto policy.\n"
        "Invalid values keep the built-in default 262144. The sixel2png -G\n"
        "dequant_threshold suboption (short form DPIXELS) takes precedence."
    },
    {
        "SIXEL_LOOKUP_PACKING",
        "choose dense LUT packing for 5bit/6bit policies\n"
        "(`linear`, `morton`, or `hilbert`; default `linear`). The matching\n"
        "suboption is packing=VALUE (short form PVALUE)."
    },
    {
        "SIXEL_LOOKUP_FHEDT_RESOLUTION",
        "choose FHEDT grid resolution (64, 128, or 256; default 64)."
    },
    {
        "SIXEL_LOOKUP_FHEDT_WEIGHTS",
        "set FHEDT channel ratios (auto or L/A/B; default auto).\n"
        "The weights suboption (:W3/1/1 or :Wauto) overrides this setting."
    },
    {
        "SIXEL_LOOKUP_FHEDT_REFINE",
        "enable corner refinement on FHEDT boundary cells (0 or 1; default 1)."
    },
    {
        "SIXEL_LOOKUP_FHEDT_USE_DIST2",
        "reuse EDT distances to skip corner refinement (0 or 1; default 0)."
    },
    {
        "SIXEL_LOOKUP_FHEDT_USE_CACHE",
        "enable a small FHEDT lookup cache keyed by voxel coordinates\n"
        "(0 or 1; default 0)."
    },
    {
        "SIXEL_LOOKUP_FHEDT_SHARED",
        "share the FHEDT grid between workers after building it once\n"
        "(0 or 1; default 1)."
    },
    {
        "SIXEL_LOOKUP_CERTLUT_SHARED_INSTANCE",
        "share the CERTLUT cache across threads (0 or 1; default 0) when\n"
        "--lookup-policy does not set shared_instance explicitly."
    },
    {
        "SIXEL_LOOKUP_5BIT_SHARED_INSTANCE",
        "share the 5bit LUT across threads without locks\n"
        "(0 or 1; default 1) when --lookup-policy does not set\n"
        "shared_instance explicitly."
    },
    {
        "SIXEL_LOOKUP_6BIT_SHARED_INSTANCE",
        "share the 6bit LUT across threads without locks\n"
        "(0 or 1; default 1) when --lookup-policy does not set\n"
        "shared_instance explicitly."
    },
    {
        "SIXEL_LOOKUP_FHEDT_TILE_XY",
        "set FHEDT tile width/height; adaptive defaults shrink tiles for\n"
        "diverse palettes and grow them for skewed palettes."
    },
    {
        "SIXEL_LOOKUP_FHEDT_TILE_DEPTH",
        "set FHEDT tile depth; follows the same adaptive policy as\n"
        "SIXEL_LOOKUP_FHEDT_TILE_XY."
    },
    {
        "SIXEL_LOOKUP_FHEDT_FIRST_TOUCH",
        "zero FHEDT tiles before the EDT so NUMA systems can place pages on\n"
        "the worker that will consume them (0 or 1; default 0)."
    },
    {
        "SIXEL_FHEDT_TILE_XY",
        "compatibility alias for SIXEL_LOOKUP_FHEDT_TILE_XY. Shares the same\n"
        "semantics and adaptive defaults."
    },
    {
        "SIXEL_FHEDT_TILE_DEPTH",
        "compatibility alias for SIXEL_LOOKUP_FHEDT_TILE_DEPTH. Shares the\n"
        "same semantics and adaptive defaults."
    },
    {
        "SIXEL_FHEDT_FIRST_TOUCH",
        "compatibility alias for SIXEL_LOOKUP_FHEDT_FIRST_TOUCH. Same\n"
        "behaviour and defaults."
    },
    {
        "SIXEL_LOG_PATH",
        "write the shared JSON timeline log when set. The\n"
        "-J/--log-path option takes precedence."
    },
    {
        "SIXEL_LOG_LINES",
        "enable timeline line events and log every Nth line. Values below\n"
        "1 and legacy invalid tokens select every line. The\n"
        "-x *:log_lines=VALUE suboption takes precedence."
    },
    {
        "SIXEL_VULKAN_DEVICE",
        "select the Vulkan GPU by physical-device index or a substring of\n"
        "its name. The default prefers discrete, then integrated, virtual\n"
        "and CPU devices."
    },
    {
        "SIXEL_KMEANS_GPU_PROFILE",
        "with kmeans_backend tracing, 'cpu-stages' runs staged binning,\n"
        "PCA and scoring on the CPU for comparison with the GPU."
    },
    {
        "SIXEL_VULKAN_SHADER",
        "force the Vulkan shader source: 'prebuilt' uses only the SPIR-V\n"
        "embedded at build time, 'runtime' compiles the embedded GLSL with\n"
        "libshaderc. The default tries prebuilt first."
    },
    {
        "SIXEL_VULKAN_DEBUG",
        "print the selected Vulkan device, shader source and dispatch\n"
        "timing to stderr when set to a nonzero value."
    }
};

static char const g_option_help_fallback[] =
    "    Refer to \"img2sixel -H\" for more details.\n";

static size_t
img2sixel_option_help_count(void)
{
    return sizeof(g_option_help_table) /
        sizeof(g_option_help_table[0]);
}

static char const g_img2sixel_optstring[] =
    "o:"
    "=:0:"
    ".:"
    "L:#:786Rp:m:M:eb:Id:f:s:c:w:h:r:q:Q:F:a:_:~:G:j:x:J:y:z:K:"
    "kil:T:t:ugvSn:"
    "PE:U:B:N:A:+:Z:C:D@:"
    "OVX:W:H%:1:2:3:4:5:";

static int
img2sixel_option_allows_leading_dash(int short_opt)
{
    /*
     * The options below accept file paths and we must not treat values that
     * start with '-' as missing arguments.  Users legitimately pass
     * "-p"-prefixed names through -o when they want files that happen to
     * look like short options.
     */
    if (short_opt == 'o' || short_opt == 'J') {
        return 1;
    }

    return 0;
}

static int
img2sixel_allows_leading_dash_cb(int short_opt, void *user_data)
{
    (void)user_data;

    return img2sixel_option_allows_leading_dash(short_opt);
}

static void img2sixel_report_missing_argument(int short_opt);

static void
img2sixel_report_missing_argument_callback(int short_opt, void *user_data)
{
    (void)user_data;

    img2sixel_report_missing_argument(short_opt);
}

static int
img2sixel_guard_missing_argument(int short_opt, char *const *argv)
{
    return cli_guard_missing_argument(short_opt,
                                      argv,
                                      optarg,
                                      &optind,
                                      g_img2sixel_optstring,
                                      g_option_help_table,
                                      img2sixel_option_help_count(),
                                      img2sixel_allows_leading_dash_cb,
                                      NULL,
                                      img2sixel_report_missing_argument_callback,
                                      NULL);
}

static void
img2sixel_print_option_help(FILE *stream)
{
    cli_print_option_help(stream,
                          g_option_help_table,
                          img2sixel_option_help_count());
}

static size_t
img2sixel_env_help_count(void)
{
    return sizeof(g_env_help_table) /
        sizeof(g_env_help_table[0]);
}

static void
img2sixel_print_env_help(FILE *stream)
{
    size_t name_width;
    size_t index;

    name_width = 27u;

    fprintf(stream, "Environment variables:\n");

    for (index = 0u; index < img2sixel_env_help_count(); ++index) {
        cli_env_help_t const *entry;
        char const *line_start;

        entry = &g_env_help_table[index];
        line_start = entry->help;

        while (line_start != NULL && line_start[0] != '\0') {
            char const *line_end;
            char const *name_field;
            size_t line_length;

            line_end = strchr(line_start, '\n');
            if (line_end == NULL) {
                line_length = strlen(line_start);
            } else {
                line_length = (size_t)(line_end - line_start);
            }

            if (line_start == entry->help) {
                name_field = entry->name;
            } else {
                name_field = "";
            }

            fprintf(stream,
                    "%-*s %.*s\n",
                    (int)name_width,
                    name_field,
                    (int)line_length,
                    line_start);

            if (line_end == NULL) {
                break;
            }

            line_start = line_end + 1u;
        }
    }
}

static void
img2sixel_print_clipboard_hint(void)
{
    fprintf(stderr,
            "The pseudo file \"clipboard:\" mirrors the desktop clipboard.\n"
            "Use \"clipboard:\" for SIXEL text, or prefix with \"png:\" or\n"
            "\"tiff:\" to request image snapshots.\n");
}

static size_t
img2sixel_utf8_expected_length(unsigned char byte)
{
    size_t length;

    length = 1u;

    if ((byte & 0x80u) == 0u) {
        length = 1u;
    } else if ((byte & 0xE0u) == 0xC0u) {
        length = 2u;
    } else if ((byte & 0xF0u) == 0xE0u) {
        length = 3u;
    } else if ((byte & 0xF8u) == 0xF0u) {
        length = 4u;
    }

    return length;
}

/*
 * Trim a byte length to a UTF-8 boundary so diagnostics never keep
 * half of a multibyte sequence when a preview is clipped.
 */
static size_t
img2sixel_utf8_trim_length(char const *text, size_t length)
{
    size_t index;
    size_t available;
    size_t required;
    unsigned char byte;

    index = length;
    available = 0u;
    required = 0u;
    byte = 0u;

    while (index > 0u) {
        byte = (unsigned char)text[index - 1u];
        if ((byte & 0xC0u) != 0x80u) {
            required = img2sixel_utf8_expected_length(byte);
            available = length - (index - 1u);
            if (available >= required) {
                return length;
            }
            length = index - 1u;
            index = length;
            continue;
        }
        --index;
    }

    return length;
}

static char *
img2sixel_ascii_lower_copy(char const *source)
{
    char *result;
    size_t index;
    size_t length;

    result = NULL;
    index = 0u;
    length = 0u;

    if (source == NULL) {
        return NULL;
    }

    length = strlen(source);
    result = (char *)malloc(length + 1u);
    if (result == NULL) {
        return NULL;
    }

    while (index < length) {
        result[index] = (char)tolower((unsigned char)source[index]);
        ++index;
    }
    result[length] = '\0';

    return result;
}

/*
 * Copy a diagnostic string into a fixed buffer while always keeping it
 * NUL-terminated. This avoids format-truncation warnings with -Werror.
 */
static void
img2sixel_copy_truncated(char *destination,
                         size_t destination_size,
                         char const *source)
{
    size_t copy_length;

    if (destination == NULL || destination_size == 0u) {
        return;
    }

    copy_length = 0u;
    if (source != NULL) {
        copy_length = strlen(source);
        if (copy_length >= destination_size) {
            copy_length = destination_size - 1u;
        }
        memcpy(destination, source, copy_length);
    }
    destination[copy_length] = '\0';
}

static int
img2sixel_safe_size_add(size_t *total, size_t addend)
{
    if (total == NULL) {
        return -1;
    }
    if (addend > SIZE_MAX - *total) {
        return -1;
    }
    *total += addend;
    return 0;
}

static int
img2sixel_diag_mode_is_code(void)
{
    return sixel_diagnostics_mode_is_code();
}

static int
img2sixel_diag_mode_is_quiet(void)
{
    if (!img2sixel_diag_mode_is_code()) {
        return 0;
    }
    return sixel_diagnostics_quiet_is_enabled();
}

static void
img2sixel_format_invalid_argument_message(char *buffer,
                                          size_t buffer_size,
                                          int short_opt,
                                          char const *argument_text,
                                          char const *long_opt,
                                          char const *detail,
                                          char const *help_text)
{
    size_t offset;
    int written;

    offset = 0u;
    written = 0;
    if (buffer == NULL || buffer_size == 0u) {
        return;
    }
    if (argument_text == NULL) {
        argument_text = "(missing)";
    }
    if (long_opt == NULL) {
        long_opt = "?";
    }
    if (help_text == NULL) {
        help_text = "";
    }

    buffer[0] = '\0';
    written = snprintf(buffer,
                       buffer_size,
                       "\\fW'%s'\\fP is invalid argument for "
                       "\\fB-%c\\fP,\\fB--%s\\fP option:\n\n",
                       argument_text,
                       (char)short_opt,
                       long_opt);
    if (written < 0) {
        return;
    }
    if ((size_t)written >= buffer_size) {
        return;
    }
    offset = (size_t)written;

    if (detail != NULL && detail[0] != '\0') {
        written = snprintf(buffer + offset,
                           buffer_size - offset,
                           "%s\n\n",
                           detail);
        if (written < 0) {
            return;
        }
        if ((size_t)written >= buffer_size - offset) {
            return;
        }
        offset += (size_t)written;
    }

    if (offset >= buffer_size) {
        return;
    }
    (void)snprintf(buffer + offset,
                   buffer_size - offset,
                   "%s",
                   help_text);
}

enum {
    IMG2SIXEL_CMS_ENGINE_CHOICE_NONE = 0,
    IMG2SIXEL_CMS_ENGINE_CHOICE_AUTO = 1,
    IMG2SIXEL_CMS_ENGINE_CHOICE_BUILTIN = 2,
    IMG2SIXEL_CMS_ENGINE_CHOICE_LCMS2 = 3,
    IMG2SIXEL_CMS_ENGINE_CHOICE_COLORSYNC = 4
};

static sixel_option_choice_t const g_img2sixel_cms_engine_choices[] = {
    { "none", IMG2SIXEL_CMS_ENGINE_CHOICE_NONE },
    { "off", IMG2SIXEL_CMS_ENGINE_CHOICE_NONE },
    { "disabled", IMG2SIXEL_CMS_ENGINE_CHOICE_NONE },
    { "auto", IMG2SIXEL_CMS_ENGINE_CHOICE_AUTO },
    { "builtin", IMG2SIXEL_CMS_ENGINE_CHOICE_BUILTIN },
    { "lcms2", IMG2SIXEL_CMS_ENGINE_CHOICE_LCMS2 },
    { "lcms", IMG2SIXEL_CMS_ENGINE_CHOICE_LCMS2 },
    { "colorsync", IMG2SIXEL_CMS_ENGINE_CHOICE_COLORSYNC },
    { "color-sync", IMG2SIXEL_CMS_ENGINE_CHOICE_COLORSYNC }
};

static char const *
img2sixel_cms_engine_canonical_name(int choice_value)
{
    switch (choice_value) {
    case IMG2SIXEL_CMS_ENGINE_CHOICE_NONE:
        return "none";
    case IMG2SIXEL_CMS_ENGINE_CHOICE_AUTO:
        return "auto";
    case IMG2SIXEL_CMS_ENGINE_CHOICE_BUILTIN:
        return "builtin";
    case IMG2SIXEL_CMS_ENGINE_CHOICE_LCMS2:
        return "lcms2";
    case IMG2SIXEL_CMS_ENGINE_CHOICE_COLORSYNC:
        return "colorsync";
    default:
        break;
    }

    return NULL;
}

static int
img2sixel_apply_loader_cms_engine(char const *value,
                                  char *error_buffer,
                                  size_t error_buffer_size)
{
    char const *canonical_name;
    char const *detail_source;
    sixel_option_choice_result_t match_result;
    char match_detail[512];
    char *lower_value;
    int matched_choice;
    int status;

    canonical_name = NULL;
    detail_source = NULL;
    match_result = SIXEL_OPTION_CHOICE_NONE;
    match_detail[0] = '\0';
    lower_value = NULL;
    matched_choice = 0;
    status = 0;

    if (error_buffer != NULL && error_buffer_size > 0u) {
        error_buffer[0] = '\0';
    }

    lower_value = img2sixel_ascii_lower_copy(
        value != NULL ? value : "");
    if (lower_value == NULL) {
        if (error_buffer != NULL && error_buffer_size > 0u) {
            (void)snprintf(error_buffer,
                           error_buffer_size,
                           "failed to allocate temporary memory while "
                           "parsing cms-engine.");
        }
        return -1;
    }

    match_result = sixel_option_match_choice(
        lower_value,
        g_img2sixel_cms_engine_choices,
        sizeof(g_img2sixel_cms_engine_choices) /
            sizeof(g_img2sixel_cms_engine_choices[0]),
        &matched_choice,
        match_detail,
        sizeof(match_detail));
    free(lower_value);
    lower_value = NULL;

    if (match_result == SIXEL_OPTION_CHOICE_AMBIGUOUS) {
        sixel_option_report_ambiguous_prefix(
            value != NULL ? value : "",
            match_detail,
            error_buffer,
            error_buffer_size);
        if (error_buffer != NULL && error_buffer_size > 0u
            && error_buffer[0] == '\0') {
            detail_source = sixel_helper_get_additional_message();
            if (detail_source != NULL && detail_source[0] != '\0') {
                img2sixel_copy_truncated(error_buffer,
                                         error_buffer_size,
                                         detail_source);
            }
        }
        return -1;
    }
    if (match_result != SIXEL_OPTION_CHOICE_MATCH) {
        sixel_option_report_invalid_choice(
            "cms-engine accepts none, auto, builtin, lcms2, or colorsync.",
            match_detail,
            error_buffer,
            error_buffer_size);
        if (error_buffer != NULL && error_buffer_size > 0u
            && error_buffer[0] == '\0') {
            detail_source = sixel_helper_get_additional_message();
            if (detail_source != NULL && detail_source[0] != '\0') {
                img2sixel_copy_truncated(error_buffer,
                                         error_buffer_size,
                                         detail_source);
            }
        }
        return -1;
    }

    canonical_name = img2sixel_cms_engine_canonical_name(matched_choice);
    if (canonical_name == NULL) {
        if (error_buffer != NULL && error_buffer_size > 0u) {
            (void)snprintf(error_buffer,
                           error_buffer_size,
                           "internal error: unknown cms-engine choice.");
        }
        return -1;
    }

    status = img2sixel_compat_setenv("SIXEL_LOADER_CMS_ENGINE",
                                     canonical_name);
    if (status != 0) {
        if (error_buffer != NULL && error_buffer_size > 0u) {
            (void)snprintf(error_buffer,
                           error_buffer_size,
                           "failed to set environment variable "
                           "'SIXEL_LOADER_CMS_ENGINE'");
        }
        return -1;
    }

    return 0;
}

static void
img2sixel_report_invalid_argument(int short_opt,
                                  char const *value,
                                  char const *detail)
{
    char *buffer;
    char fallback_buffer[2048];
    char argument_copy[1024];
    cli_option_help_t const *entry;
    char const *long_opt;
    char const *help_text;
    char const *argument;
    size_t detail_length;
    size_t help_length;
    size_t header_size;
    size_t required_size;
    size_t argument_length;
    size_t argument_copy_length;

    buffer = NULL;
    memset(fallback_buffer, 0, sizeof(fallback_buffer));
    memset(argument_copy, 0, sizeof(argument_copy));
    entry = cli_find_option_help(g_option_help_table,
                                 img2sixel_option_help_count(),
                                 short_opt);
    long_opt = (entry != NULL && entry->long_opt != NULL)
        ? entry->long_opt : "?";
    help_text = (entry != NULL && entry->help != NULL)
        ? entry->help : g_option_help_fallback;
    argument = (value != NULL && value[0] != '\0')
        ? value : "(missing)";
    detail_length = 0u;
    help_length = strlen(help_text);
    header_size = 0u;
    required_size = 1u;
    argument_length = strlen(argument);
    argument_copy_length = argument_length;
    if (argument_copy_length >= sizeof(argument_copy)) {
        argument_copy_length = sizeof(argument_copy) - 1u;
        argument_copy_length = img2sixel_utf8_trim_length(argument,
                                                          argument_copy_length);
    }
    memcpy(argument_copy, argument, argument_copy_length);
    argument_copy[argument_copy_length] = '\0';

    if (img2sixel_diag_mode_is_quiet() != 0) {
        if (detail != NULL && detail[0] != '\0') {
            (void)snprintf(
                fallback_buffer,
                sizeof(fallback_buffer),
                "'%s' is invalid argument for -%c,--%s option:\n\n%s",
                argument_copy,
                (char)short_opt,
                long_opt,
                detail);
        } else {
            (void)snprintf(
                fallback_buffer,
                sizeof(fallback_buffer),
                "'%s' is invalid argument for -%c,--%s option.",
                argument_copy,
                (char)short_opt,
                long_opt);
        }
        sixel_helper_set_additional_message(fallback_buffer);
        return;
    }

    if (detail != NULL) {
        detail_length = strlen(detail);
    }
    if (img2sixel_safe_size_add(&header_size,
                                sizeof("\\fW'") - 1u) != 0
        || img2sixel_safe_size_add(&header_size,
                                   argument_copy_length) != 0
        || img2sixel_safe_size_add(
               &header_size,
               sizeof("'\\fP is invalid argument for \\fB-") - 1u) != 0
        || img2sixel_safe_size_add(&header_size, 1u) != 0
        || img2sixel_safe_size_add(&header_size,
                                   sizeof("\\fP,\\fB--") - 1u) != 0
        || img2sixel_safe_size_add(&header_size,
                                   strlen(long_opt)) != 0
        || img2sixel_safe_size_add(&header_size,
                                   sizeof("\\fP option:\n\n") - 1u) != 0) {
        required_size = 0u;
    } else if (img2sixel_safe_size_add(&required_size,
                                       header_size) != 0
               || img2sixel_safe_size_add(&required_size,
                                          help_length) != 0) {
        required_size = 0u;
    } else if (detail_length > 0u
               && (img2sixel_safe_size_add(&required_size,
                                           detail_length) != 0
                   || img2sixel_safe_size_add(&required_size, 2u) != 0)) {
        required_size = 0u;
    }

    if (required_size > 0u) {
        buffer = (char *)malloc(required_size);
    }
    if (buffer != NULL) {
        img2sixel_format_invalid_argument_message(buffer,
                                                  required_size,
                                                  short_opt,
                                                  argument_copy,
                                                  long_opt,
                                                  detail,
                                                  help_text);
        sixel_helper_set_additional_message(buffer);
        free(buffer);
        return;
    }

    img2sixel_format_invalid_argument_message(fallback_buffer,
                                              sizeof(fallback_buffer),
                                              short_opt,
                                              argument_copy,
                                              long_opt,
                                              detail,
                                              help_text);
    sixel_helper_set_additional_message(fallback_buffer);
}

static void
img2sixel_report_missing_argument(int short_opt)
{
    cli_report_missing_argument("img2sixel",
                                g_option_help_fallback,
                                g_option_help_table,
                                img2sixel_option_help_count(),
                                short_opt);
}

static void
img2sixel_report_unrecognized_option(int short_opt, char const *token)
{
    cli_report_unrecognized_option("img2sixel", short_opt, token);
}

static void
img2sixel_handle_getopt_error(int short_opt, char const *token)
{
    cli_option_help_t const *entry;
    cli_option_help_t const *long_entry;
    char const *long_name;

    entry = NULL;
    long_entry = NULL;
    long_name = NULL;

    if (short_opt > 0) {
        entry = cli_find_option_help(g_option_help_table,
                                     img2sixel_option_help_count(),
                                     short_opt);
        if (entry != NULL) {
            img2sixel_report_missing_argument(short_opt);
            return;
        }
    }

    if (token != NULL && token[0] != '\0') {
        if (strncmp(token, "--", 2) == 0) {
            long_name = token + 2;
        } else if (token[0] == '-') {
            long_name = token + 1;
        }
        if (long_name != NULL && long_name[0] != '\0') {
            long_entry = cli_find_option_help_by_long_name(
                g_option_help_table,
                img2sixel_option_help_count(),
                long_name);
            if (long_entry != NULL) {
                img2sixel_report_missing_argument(long_entry->short_opt);
                return;
            }
        }
    }

    img2sixel_report_unrecognized_option(short_opt, token);
}



/* output available loader names to the target stream */
static
void img2sixel_print_available_loaders(FILE *stream)
{
    size_t loader_count;
    char const **loader_names;
    size_t loader_index;

    loader_count = 0;
    loader_names = NULL;
    loader_index = 0;

    loader_count = sixel_helper_get_available_loader_names(NULL, 0);
    if (loader_count > 0) {
        loader_names = (char const **)malloc(loader_count *
                                             sizeof(char const *));
        if (loader_names != NULL) {
            if (sixel_helper_get_available_loader_names(loader_names,
                                                        loader_count)
                != loader_count) {
                free(loader_names);
                loader_names = NULL;
                loader_count = 0;
            }
        }
    }

    fprintf(stream, "available loaders:\n");
    if (loader_names != NULL && loader_count > 0) {
        for (loader_index = 0; loader_index < loader_count;
             ++loader_index) {
            fprintf(stream, "  %s\n", loader_names[loader_index]);
        }
    } else if (loader_count > 0) {
        fprintf(stream, "  (enumeration failed)\n");
    } else {
        fprintf(stream, "  (none)\n");
    }
    free(loader_names);
    fprintf(stream, "\n");
}

/* output version info to STDOUT */
static
void img2sixel_show_version(void)
{
    printf("img2sixel " PACKAGE_VERSION "\n"
           "\n"
           "configured with:\n"
           "  libcurl: "
#ifdef HAVE_LIBCURL
           "yes\n"
#else
           "no\n"
#endif
           "  libfetch: "
#ifdef HAVE_LIBFETCH
           "yes\n"
#else
           "no\n"
#endif
           "  WinHTTP: "
#ifdef HAVE_WINHTTP
           "yes\n"
#else
           "no\n"
#endif
           "  libpng: "
#ifdef HAVE_LIBPNG
           "yes\n"
#else
           "no\n"
#endif
           "  libjpeg: "
#ifdef HAVE_JPEG
           "yes\n"
#else
           "no\n"
#endif
           "  libwebp: "
#ifdef HAVE_WEBP
           "yes\n"
#else
           "no\n"
#endif
           "  gdk-pixbuf2: "
#ifdef HAVE_GDK_PIXBUF2
           "yes\n"
#else
           "no\n"
#endif
           "  GD: "
#ifdef HAVE_GD
           "yes\n"
#else
           "no\n"
#endif
           "  WIC: "
#ifdef HAVE_WIC
           "yes\n"
#else
           "no\n"
#endif
           "  CoreGraphics: "
#ifdef HAVE_COREGRAPHICS
           "yes\n"
#else
           "no\n"
#endif
           "\n"
          );

    img2sixel_print_available_loaders(stdout);
}


/* output help messages to STDOUT */
static
void img2sixel_show_help(void)
{
    fprintf(stdout,
            "Usage: img2sixel [Options] imagefiles\n"
            "       img2sixel [Options] < imagefile\n"
            "\n"
            "Options:\n");
    img2sixel_print_option_help(stdout);
    fprintf(stdout,
            "\n"
            "Special targets:\n"
            "  clipboard:             exchange data with the desktop clipboard.\n"
            "                         Prefix with png: or tiff: when writing to\n"
            "                         request image snapshots.\n"
            "\n");
    img2sixel_print_env_help(stdout);
    fprintf(stdout, "\n");
    img2sixel_print_available_loaders(stdout);
}


#if HAVE_SIGNAL

/*
 * Use sig_atomic_t storage for signal handlers and worker-thread polling.
 * The callback reads this flag from worker threads to stop looped output.
 */
static volatile sig_atomic_t signaled = 0;

static void
signal_handler(int sig)
{
    signaled = sig;
}

static int
signal_cancel_callback(void *context)
{
    (void)context;

    return signaled != 0;
}

#endif

static int
img2sixel_option_parse_detail_to_code(char const *detail_source)
{
    if (detail_source == NULL || detail_source[0] == '\0') {
        return 0;
    }
    if (strstr(detail_source, "unrecognized option") != NULL) {
        return 1;
    }
    if (strstr(detail_source, "missing argument for") != NULL) {
        return 2;
    }
    if (strstr(detail_source, "ambiguous prefix") != NULL) {
        return 3;
    }
    if (strstr(detail_source, "unknown option base value") != NULL) {
        return 4;
    }
    if (strstr(detail_source, "unknown suboption key") != NULL) {
        return 5;
    }
    if (strstr(detail_source, "unknown suboption value") != NULL) {
        return 6;
    }
    if (strstr(detail_source,
               "suboption must be written as key=value") != NULL) {
        return 7;
    }
    if (strstr(detail_source, "cms-engine accepts") != NULL) {
        return 9;
    }
    if (strstr(detail_source, "invalid argument for") != NULL) {
        return 8;
    }

    return 0;
}

static char const *
img2sixel_option_parse_code_name(int detail_code)
{
    switch (detail_code) {
    case 1:
        return "UNRECOGNIZED_OPTION";
    case 2:
        return "MISSING_ARGUMENT";
    case 3:
        return "AMBIGUOUS_PREFIX";
    case 4:
        return "UNKNOWN_BASE_VALUE";
    case 5:
        return "UNKNOWN_SUBOPTION_KEY";
    case 6:
        return "UNKNOWN_SUBOPTION_VALUE";
    case 7:
        return "SUBOPTION_FORMAT";
    case 8:
        return "INVALID_ARGUMENT";
    case 9:
        return "INVALID_CMS_ENGINE";
    default:
        break;
    }

    return "BAD_ARGUMENT";
}

static void
img2sixel_emit_option_parse_diagnostic(int status, char const *detail_source)
{
    char const *code_name;
    int detail_code;

    /*
     * Human diagnostics already describe the failure.  Keep the machine
     * header opt-in, including getopt failures before encoder setup, using
     * the same environment/CLI policy as the rest of option reporting.
     */
    if (!img2sixel_diag_mode_is_code()) {
        return;
    }

    code_name = "ERROR";
    detail_code = 0;

    if (status == SIXEL_BAD_ARGUMENT) {
        detail_code = img2sixel_option_parse_detail_to_code(detail_source);
        code_name = img2sixel_option_parse_code_name(detail_code);
    } else if (status == SIXEL_BAD_ALLOCATION) {
        code_name = "BAD_ALLOCATION";
    } else if (status == SIXEL_BAD_CLIPBOARD) {
        code_name = "BAD_CLIPBOARD";
    } else if (status == SIXEL_RUNTIME_ERROR) {
        code_name = "RUNTIME_ERROR";
    }

    fprintf(stderr,
            "LSXCLI1|phase=option_parse|rc=%d|code=%s\n",
            status,
            code_name);
}

static int
img2sixel_exit_code(SIXELSTATUS status)
{
#if defined(LIBSIXEL_OPENVMS)
    /*
     * OpenVMS condition values use the low severity bit for success.  A plain
     * return value of 1 therefore looks successful to GNV bash and becomes
     * `$? == 0`.  Keep the shell-facing contract POSIX-like by returning 0 for
     * success and even non-zero values for failures.  Set the inhibit-message
     * bit so DCL does not print an extra condition-code line into TAP logs.
     */
    enum { IMG2SIXEL_OPENVMS_INHIBIT_MSG = 0x10000000 };

    switch (status) {
    case SIXEL_OK:
        return 0;
    case SIXEL_BAD_ARGUMENT:
        return IMG2SIXEL_OPENVMS_INHIBIT_MSG | 2;
    case SIXEL_BAD_CLIPBOARD:
        return IMG2SIXEL_OPENVMS_INHIBIT_MSG | 4;
    default:
        return IMG2SIXEL_OPENVMS_INHIBIT_MSG | 4;
    }
#else
    /*
     * Map SIXEL_STATUS to stable process exit codes.
     *
     * - 0: success.
     * - 1: generic runtime failure.
     * - 2: invalid arguments or usage.
     * - 3: clipboard-related failures.
     *
     * This avoids returning -1, which yields platform-dependent exit
     * codes (e.g., 255 on POSIX, 127 on Windows).
     */
    switch (status) {
    case SIXEL_OK:
        return 0;
    case SIXEL_BAD_ARGUMENT:
        return 2;
    case SIXEL_BAD_CLIPBOARD:
        return 3;
    default:
        return 1;
    }
#endif
}

typedef struct img2sixel_parsed_option {
    int code;
    int optopt_value;
    char const *argument;
    char const *token;
} img2sixel_parsed_option_t;

int
img2sixel_main(int argc, char *argv[])
{
    SIXELSTATUS status = SIXEL_FALSE;
    int n;
    int exit_code;
    sixel_encoder_t *encoder = NULL;
    img2sixel_completion_policy_t *completion_policy;
    int completion_cli_result;
    int completion_exit_status;
#if HAVE_GETOPT_LONG
    int long_opt;
    int option_index;
#endif  /* HAVE_GETOPT_LONG */
    char const *optstring;
#if HAVE_GETOPT_LONG
    struct option long_options[] = {
        {"outfile",               required_argument,  &long_opt, 'o'},
        {"threading-policy",      required_argument,  &long_opt, '='},
        {"precision-policy",      required_argument,  &long_opt, '.'},
        {"7bit-mode",             no_argument,        &long_opt, '7'},
        {"8bit-mode",             no_argument,        &long_opt, '8'},
        {"gri-limit",             no_argument,        &long_opt, 'R'},
        {"colors",                required_argument,  &long_opt, 'p'},
        {"quantize-model",        required_argument,  &long_opt, 'Q'},
        {"sampling-policy",       required_argument,  &long_opt, '4'},
        {"binning-policy",        required_argument,  &long_opt, '5'},
        {"merge-policy",          required_argument,  &long_opt, 'F'},
        {"cover-policy",          required_argument,  &long_opt, 'a'},
        {"clamp-policy",          required_argument,  &long_opt, '0'},
        {"snap-policy",           required_argument,  &long_opt, '_'},
        {"mapfile",               required_argument,  &long_opt, 'm'},
        {"mapfile-output",        required_argument,  &long_opt, 'M'},
        {"monochrome",            no_argument,        &long_opt, 'e'},
        {"high-color",            no_argument,        &long_opt, 'I'},
        {"builtin-palette",       required_argument,  &long_opt, 'b'},
        {"diffusion",             required_argument,  &long_opt, 'd'},
        {"find-largest",          required_argument,  &long_opt, 'f'},
        {"select-color",          required_argument,  &long_opt, 's'},
        {"crop",                  required_argument,  &long_opt, 'c'},
        {"width",                 required_argument,  &long_opt, 'w'},
        {"height",                required_argument,  &long_opt, 'h'},
        {"resampling",            required_argument,  &long_opt, 'r'},
        {"quality",               required_argument,  &long_opt, 'q'},
        {"lookup-policy",         required_argument,  &long_opt, '~'},
        {"gpu-policy",            required_argument,  &long_opt, 'G'},
        {"runtime-policy",        required_argument,  &long_opt, 'j'},
        {"diagnostics",           required_argument,  &long_opt, 'x'},
        {"log-path",              required_argument,  &long_opt, 'J'},
        {"clipboard-policy",      required_argument,  &long_opt, 'y'},
        {"terminal-policy",       required_argument,  &long_opt, 'z'},
        {"completion-policy",     required_argument,  &long_opt, 'K'},
        {"palette-type",          required_argument,  &long_opt, 't'},
        {"insecure",              no_argument,        &long_opt, 'k'},
        {"invert",                no_argument,        &long_opt, 'i'},
        {"loop-control",          required_argument,  &long_opt, 'l'},
        {"start-frame",          required_argument,  &long_opt, 'T'},
        {"use-macro",             no_argument,        &long_opt, 'u'},
        {"ignore-delay",          no_argument,        &long_opt, 'g'},
        {"verbose",               no_argument,        &long_opt, 'v'},
        {"loaders",               required_argument,  &long_opt, 'L'},
        {"cms-engine",            required_argument,  &long_opt, '#'},
        {"static",                no_argument,        &long_opt, 'S'},
        {"macro-number",          required_argument,  &long_opt, 'n'},
        {"penetrate",             no_argument,        &long_opt, 'P'}, /* deprecated */
        {"encode-policy",         required_argument,  &long_opt, 'E'},
        {"output-colorspace",     required_argument,  &long_opt, 'U'},
        {"clustering-colorspace", required_argument,  &long_opt, 'X'},
        {"working-colorspace",    required_argument,  &long_opt, 'W'},
        {"bgcolor",               required_argument,  &long_opt, 'B'},
        {"background-policy", required_argument, &long_opt, 'N'},
        {"alpha-policy",          required_argument,  &long_opt, 'A'},
        {"transparent-offset",    required_argument,  &long_opt, '+'},
        {"update-policy",         required_argument,  &long_opt, 'Z'},
        {"complexion-score",      required_argument,  &long_opt, 'C'}, /* deprecated */
        {"pipe-mode",             no_argument,        &long_opt, 'D'}, /* deprecated */
        {"drcs",                  required_argument,  &long_opt, '@'},
        {"ormode",                no_argument,        &long_opt, 'O'},
        {"env",                   required_argument,  &long_opt, '%'},
        {"show-completion",       required_argument,  &long_opt, '1'},
        {"install-completion",    required_argument,  &long_opt, '2'},
        {"uninstall-completion",  required_argument,  &long_opt, '3'},
        {"version",               no_argument,        &long_opt, 'V'},
        {"help",                  no_argument,        &long_opt, 'H'},
        {0, 0, 0, 0}
    };
#endif  /* HAVE_GETOPT_LONG */
    char detail_buffer[2048];
    char const *detail_source = NULL;
    int detail_limit;
    img2sixel_parsed_option_t *parsed_options;
    img2sixel_parsed_option_t *grown_options;
    size_t parsed_count;
    size_t parsed_capacity;
    size_t parsed_index;
    int parse_unknown_option;
    int parse_terminal_optind;
    int option_parse_failed;
    img2sixel_parsed_option_t current_option;
    img2sixel_color_job_t color_job;
    SIXELSTATUS color_cleanup_status;

    n = 0;
    completion_cli_result = 0;
    completion_exit_status = 0;
    completion_policy = NULL;
#if HAVE_GETOPT_LONG
    long_opt = 0;
    option_index = 0;
#endif  /* HAVE_GETOPT_LONG */
    parsed_options = NULL;
    grown_options = NULL;
    parsed_count = 0u;
    parsed_capacity = 0u;
    parsed_index = 0u;
    parse_unknown_option = 0;
    parse_terminal_optind = 1;
    option_parse_failed = 0;
    current_option.code = 0;
    current_option.optopt_value = 0;
    current_option.argument = NULL;
    current_option.token = NULL;
    img2sixel_color_job_init(&color_job);

    sixel_tty_init_output_device(STDERR_FILENO);

    optstring = g_img2sixel_optstring;

    img2sixel_trace_topic_message("lifecycle",
                                 "main start: argc=%d",
                                 argc);

    optind = 1;
    for (;;) {

#if HAVE_GETOPT_LONG
        n = getopt_long(argc, argv, optstring,
                        long_options, &option_index);
#else
        n = getopt(argc, argv, optstring);
#endif  /* HAVE_GETOPT_LONG */

        if (n == (-1)) {
            break;
        }
#if HAVE_GETOPT_LONG
        if (n == 0) {
            n = long_opt;
        }
#endif  /* HAVE_GETOPT_LONG */

        if (n > 0) {
            if (img2sixel_guard_missing_argument(n, argv) != 0) {
                option_parse_failed = 1;
                status = SIXEL_BAD_ARGUMENT;
                goto error;
            }
        }

        current_option.code = n;
        current_option.optopt_value = optopt;
        current_option.argument = optarg;
        current_option.token = (optind > 0 && optind <= argc)
            ? argv[optind - 1]
            : NULL;

        if (parsed_count == parsed_capacity) {
            size_t new_capacity;

            new_capacity = parsed_capacity == 0u
                ? 16u
                : parsed_capacity * 2u;
            grown_options = (img2sixel_parsed_option_t *)realloc(
                parsed_options,
                new_capacity * sizeof(*parsed_options));
            if (grown_options == NULL) {
                option_parse_failed = 1;
                status = SIXEL_BAD_ALLOCATION;
                goto error;
            }
            parsed_options = grown_options;
            parsed_capacity = new_capacity;
        }
        parsed_options[parsed_count] = current_option;
        ++parsed_count;

        if (n == '?') {
            parse_unknown_option = 1;
            break;
        }
    }
    parse_terminal_optind = optind;

    for (parsed_index = 0u; parsed_index < parsed_count; ++parsed_index) {
        switch (parsed_options[parsed_index].code) {
        case '%':
            if (cli_apply_env_assignment(parsed_options[parsed_index].argument,
                                         detail_buffer,
                                         sizeof(detail_buffer)) != 0) {
                sixel_helper_set_additional_message(detail_buffer);
                option_parse_failed = 1;
                status = SIXEL_BAD_ARGUMENT;
                goto error;
            }
            break;
        case '#':
            if (img2sixel_apply_loader_cms_engine(
                    parsed_options[parsed_index].argument,
                    detail_buffer,
                    sizeof(detail_buffer)) != 0) {
                img2sixel_report_invalid_argument(
                    '#',
                    parsed_options[parsed_index].argument,
                    detail_buffer[0] != '\0'
                        ? detail_buffer
                        : NULL);
                option_parse_failed = 1;
                status = SIXEL_BAD_ARGUMENT;
                goto error;
            }
            break;
        case 'K':
            if (completion_policy == NULL) {
                completion_policy = img2sixel_completion_policy_new();
                if (completion_policy == NULL) {
                    option_parse_failed = 1;
                    status = SIXEL_BAD_ALLOCATION;
                    goto error;
                }
            }
            detail_buffer[0] = '\0';
            status = img2sixel_completion_policy_apply(
                completion_policy,
                parsed_options[parsed_index].argument,
                detail_buffer,
                sizeof(detail_buffer));
            if (SIXEL_FAILED(status)) {
                img2sixel_report_invalid_argument(
                    'K',
                    parsed_options[parsed_index].argument,
                    detail_buffer[0] != '\0' ? detail_buffer : NULL);
                option_parse_failed = 1;
                goto error;
            }
            break;
        case 'V':
            img2sixel_show_version();
            status = SIXEL_OK;
            goto end;
        case 'H':
            img2sixel_show_help();
            status = SIXEL_OK;
            goto end;
        default:
            break;
        }
    }

    if (parse_unknown_option != 0) {
        img2sixel_handle_getopt_error(
            parsed_options[parsed_count - 1u].optopt_value,
            parsed_options[parsed_count - 1u].token);
        option_parse_failed = 1;
        status = SIXEL_BAD_ARGUMENT;
        goto unknown_option_error;
    }

    /*
     * The img2sixel frontend is an interactive batch tool, so use hardware
     * concurrency by default.  User environment and --env assignments were
     * already applied above and continue to override this application default.
     */
    if (cli_apply_env_default("SIXEL_ENCODER_THREADING_POLICY",
                              "balanced") != 0) {
        sixel_helper_set_additional_message(
            "failed to set default environment variable "
            "'SIXEL_ENCODER_THREADING_POLICY'.");
        status = SIXEL_RUNTIME_ERROR;
        goto error;
    }
    if (cli_apply_env_default("SIXEL_ENCODER_THREADING_GLOBAL_BUDGET",
                              "all") != 0) {
        sixel_helper_set_additional_message(
            "failed to set default environment variable "
            "'SIXEL_ENCODER_THREADING_GLOBAL_BUDGET'.");
        status = SIXEL_RUNTIME_ERROR;
        goto error;
    }


    /*
     * img2sixel enables loader-side OSC11 probing by default only when the
     * variable is unset. User-provided values (including empty strings) win.
     */
    if (!sixel_option_loader_osc11_query_environment_is_present()) {
        if (img2sixel_compat_setenv("SIXEL_LOADER_OSC11_BG_QUERY",
                                    "1") != 0) {
            sixel_helper_set_additional_message(
                "failed to set environment variable "
                "'SIXEL_LOADER_OSC11_BG_QUERY'.");
            status = SIXEL_RUNTIME_ERROR;
            goto error;
        }
    }

    status = sixel_encoder_new(&encoder, NULL);
    if (SIXEL_FAILED(status)) {
        goto error;
    }
    sixel_encoder_defer_sixel_outfile(encoder, argc - parse_terminal_optind,
                                     argv + parse_terminal_optind);

    /*
     * Keep the interactive frontend default distinct from the library
     * default. Empty and invalid user values still count as configured and
     * therefore preserve the historical disabled behavior.
     */
    if (!sixel_option_encoder_environment_is_present(
            SIXEL_OPTFLAG_TERMINAL_POLICY)) {
        status = sixel_encoder_setopt(
            encoder,
            SIXEL_OPTFLAG_TERMINAL_POLICY,
            "1");
        if (SIXEL_FAILED(status)) {
            goto error;
        }
    }

    /* CLI loads normalize color by default; retain explicit environment. */
    if (cli_apply_env_default("SIXEL_LOADER_CMS_ENGINE", "auto") != 0) {
        status = SIXEL_RUNTIME_ERROR;
        sixel_helper_set_additional_message("failed to set CMS default");
        goto error;
    }

    sixel_option_apply_cli_suggestion_defaults();

    for (parsed_index = 0u; parsed_index < parsed_count; ++parsed_index) {
        n = parsed_options[parsed_index].code;
        optarg = (char *)parsed_options[parsed_index].argument;
        switch (n) {
        case 'V':
        case 'H':
        case '%':
        case '#':
        case 'K':
            break;
        case '?':
            img2sixel_handle_getopt_error(
                parsed_options[parsed_index].optopt_value,
                parsed_options[parsed_index].token);
            option_parse_failed = 1;
            status = SIXEL_BAD_ARGUMENT;
            goto unknown_option_error;
        case '1':
        case '2':
        case '3':
            completion_exit_status = 0;
            completion_cli_result =
                img2sixel_handle_completion_option(n,
                                                   parsed_options[
                                                       parsed_index].argument,
                                                   completion_policy,
                                                   &completion_exit_status);
            if (completion_cli_result <= 0) {
                status = SIXEL_FALSE;
                goto end;
            }
            status = SIXEL_OK;
            goto end;

        default:
            status = n == SIXEL_OPTFLAG_OUTPUT_COLORSPACE
                ? img2sixel_color_job_option(&color_job, encoder, optarg)
                : sixel_encoder_setopt(encoder, n, optarg);
            if (SIXEL_FAILED(status)) {
                detail_buffer[0] = '\0';
                detail_source = sixel_helper_get_additional_message();
                if (detail_source != NULL && detail_source[0] != '\0') {
                    detail_limit = (int)(sizeof(detail_buffer) - 1);
                    (void) snprintf(detail_buffer,
                                    sizeof(detail_buffer),
                                    "%.*s",
                                    detail_limit,
                                    detail_source);
                }
                if (status == SIXEL_BAD_ARGUMENT) {
                    img2sixel_report_invalid_argument(
                        n,
                        optarg,
                        detail_buffer[0] != '\0'
                            ? detail_buffer
                            : NULL);
                    option_parse_failed = 1;
                }
                goto error;
            }
            if (n == SIXEL_OPTFLAG_OUTFILE) {
                img2sixel_color_job_outfile(&color_job, optarg);
            } else if (n == SIXEL_OPTFLAG_DRCS) {
                color_job.drcs = 1;
            }
            break;
        }
    }
    optind = parse_terminal_optind;
    sixel_aborttrace_install_if_unhandled();

    /* set signal handler to handle SIGINT/SIGTERM/SIGHUP */
#if HAVE_SIGNAL
# if HAVE_DECL_SIGINT
    signal(SIGINT, signal_handler);
# endif
# if HAVE_DECL_SIGTERM
    signal(SIGTERM, signal_handler);
# endif
# if HAVE_DECL_SIGHUP
    signal(SIGHUP, signal_handler);
# endif
    status = sixel_encoder_set_cancel_callback(encoder,
                                               signal_cancel_callback,
                                               NULL);
    if (SIXEL_FAILED(status)) {
        goto error;
    }
#endif
    status = img2sixel_color_job_prepare(&color_job, encoder, STDOUT_FILENO,
#if HAVE_SIGNAL
                                         signal_cancel_callback,
#else
                                         NULL,
#endif
                                         NULL);
    if (SIXEL_FAILED(status)) {
        option_parse_failed = status == SIXEL_BAD_ARGUMENT;
        goto error;
    }
    img2sixel_trace_topic_message("lifecycle",
                                 "encoding dispatch: optind=%d argc=%d",
                                 optind,
                                 argc);
    if (optind >= argc) {
        status = img2sixel_color_job_encode(&color_job, encoder, NULL);
        if (SIXEL_FAILED(status) ||
            (color_job.automatic && status == SIXEL_INTERRUPTED)) {
            goto error;
        }
    } else {
        for (n = optind; n < argc; n++) {
            status = img2sixel_color_job_encode(&color_job, encoder, argv[n]);
            if (SIXEL_FAILED(status) ||
                (color_job.automatic && status == SIXEL_INTERRUPTED)) {
                goto error;
            }
        }
    }

    /* mark as success */
    status = SIXEL_OK;
    img2sixel_trace_topic_message("lifecycle",
                                 "encode completed successfully");
    goto end;

error:
    img2sixel_trace_topic_message("lifecycle",
                                 "enter error path: status=%d",
                                 status);
    if (option_parse_failed != 0) {
        img2sixel_emit_option_parse_diagnostic(
            status,
            sixel_helper_get_additional_message());
    }
    fprintf(stderr, "\n%s\n%s\n\n",
            sixel_helper_format_error(status),
            sixel_helper_get_additional_message());
    if (status == SIXEL_BAD_CLIPBOARD) {
        img2sixel_print_clipboard_hint();
        fprintf(stderr, "\n");
    }
    goto end;

unknown_option_error:
    img2sixel_trace_topic_message("lifecycle",
                                 "enter unknown-option path");
    img2sixel_emit_option_parse_diagnostic(
        status,
        sixel_helper_get_additional_message());
    fprintf(stderr,
            "\n"
            "usage: img2sixel [-78eIkiugvSPDOVH] [-= threads] [-. precision-policy] [-p colors] [-m file]\n"
            "                 [-d diffusiontype] [-Q model]\n"
            "                 [-4 samplingpolicy] [-5 binningpolicy]\n"
            "                 [-f findtype] [-s selecttype] [-c geometory] [-w width]\n"
            "                 [-h height] [-r resamplingtype] [-q quality]\n"
            "                 [-F mergepolicy] [-a coverpolicy]\n"
            "                 [-~ lookuppolicy] [-G gpupolicy]\n"
            "                 [-j runtimepolicy] [-x diagnostics]\n"
            "                 [-J logpath] [-K completionpolicy]\n"
            "                 [-l loopmode]\n"
            "                 [-t palettetype] [-n macronumber] [-C score] [-b palette]\n"
            "                 [-E encodepolicy] [-L loaderlist] [-# cmsengine]\n"
            "                 [-@ mmv:charset:path] [-1 shell] [-2 shell]\n"
            "                 [-3 shell] [-X clusteringcolorspace]\n"
            "                 [-W workingcolorspace] [-U outputcolorspace]\n"
            "                 [-B bgcolor] [-N backgroundpolicy]\n"
            "                 [-A alphapolicy]\n"
            "                 [-+ left,top]\n"
            "                 [-Z delta]\n"
            "                 [-o outfile] [filename ...]\n\n"
            "for more details, type: 'img2sixel -H'.\n\n");
    goto end;

end:
    color_cleanup_status = img2sixel_color_job_close(&color_job);
    if (SIXEL_FAILED(color_cleanup_status)) {
        fprintf(stderr, "Terminal color transport cleanup failed.\n");
        if (status == SIXEL_OK) {
            status = color_cleanup_status;
        }
    }
    img2sixel_trace_topic_message("lifecycle",
                                 "begin cleanup: status=%d",
                                 status);
    if (encoder != NULL) {
        sixel_encoder_unref(encoder);
    }
    if (parsed_options != NULL) {
        free(parsed_options);
        parsed_options = NULL;
    }
    img2sixel_completion_policy_free(completion_policy);
    exit_code = img2sixel_exit_code(status);
    img2sixel_trace_topic_message("lifecycle",
                                 "main return: exit_code=%d",
                                 exit_code);
    return exit_code;
}

#if !defined(LIBSIXEL_IMG2SIXEL_EMBEDDED)
int
main(int argc, char *argv[])
{
    int code;

    code = img2sixel_main(argc, argv);
#if defined(HAVE_WEBGPU)
    /* After Asyncify rewinds main, Emscripten's event loop can retain its
     * initial success status. Explicitly propagate a resumed CLI failure. */
    if (code != EXIT_SUCCESS) exit(code);
#endif
    return code;
}
#endif

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
