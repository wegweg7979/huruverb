/* huruverb_cli.c - offline renderer for the huruverb reverb.
 *
 *   huruverb [options] IN OUT         render a file through ffmpeg
 *   huruverb --raw [options]          f32le stereo stdin -> stdout
 *   huruverb --emit-conf [--plugin PATH] [--target NAME] [--input NAME|system]
 *                       PipeWire filter-chain block ("system" presents the
 *                       sink; a '<sink>.monitor' name becomes the native tap)
 *   huruverb --print-config [opts]    show the effective preset
 *   huruverb --list-presets
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "huruverb_dsp.h"

static void usage(FILE *out)
{
    fprintf(out,
        "Usage: huruverb [options] IN OUT | --raw [options] | --print-config [options]\n"
        "  --preset NAME       preset (./presets/NAME.verb or ~/.config/huruverb/presets)\n"
        "  --config FILE       preset file path\n"
        "  --style NAME        modern | vintage | plate\n"
        "  --space 0..1        room model (12 models, 200 ms .. 10 s)\n"
        "  --decay-rate 0.25..4   decay time multiplier\n"
        "  --predelay MS       0..500 ms\n"
        "  --character 0..1    modulation / early reflections / late echoes\n"
        "  --thickness 0..1    density and saturation (0.5 neutral)\n"
        "  --distance 0..1     proximity -> diffuse build-up\n"
        "  --brightness 0..1   spectrum and HF decay (0.5 neutral)\n"
        "  --width 0..2        0 mono, 1 true stereo, >1 side boost\n"
        "  --ducking DB        0..24 dB\n"
        "  --gate ON [HOLD]    auto gate: 0/1 and hold time in ms (0..500)\n"
        "  --freeze 0|1        freeze the reverb tank\n"
        "  --mix 0..1          dry/wet mix\n"
        "  --in DB             input level (-24..24)\n"
        "  --out DB            output level (-24..24)\n"
        "  --decay-band \"shape freq gain q\"  add a Decay Rate EQ band\n"
        "                      (shape: bell|low_shelf|high_shelf|notch)\n"
        "  --post-band \"shape freq gain q\"   add a Post EQ band\n"
        "                      (shape: bell|low_shelf|high_shelf|low_cut|high_cut)\n"
        "  --rate HZ           sample rate for --raw / decode (default 48000)\n"
        "  --raw               raw f32le stereo on stdin -> stdout\n"
        "  --emit-conf         print the PipeWire filter-chain config block\n"
        "  --plugin PATH       plugin path to write into the emitted config\n"
        "  --target NAME       hardware sink to attach the chain playback to\n"
        "  --print-config      print the effective preset and exit\n"
        "  --list-presets      list preset names\n");
}

static void list_presets(void)
{
    const char *xdg = getenv("XDG_CONFIG_HOME");
    char dir[512];
    if (xdg && *xdg) snprintf(dir, sizeof(dir), "%s/huruverb/presets", xdg);
    else snprintf(dir, sizeof(dir), "%s/.config/huruverb/presets",
                  getenv("HOME") ? getenv("HOME") : ".");
    char cmd[700];
    snprintf(cmd, sizeof(cmd),
             "for d in presets '%s'; do ls -1 \"$d\" 2>/dev/null; done | "
             "sed -n 's/\\.verb$//p' | sort -u", dir);
    if (system(cmd) != 0) { /* ls noise is fine */ }
}

static void print_line(const char *line, void *ud)
{
    (void)ud;
    puts(line);
}


/* Requested node latency in frames: $HURUVERB_LATENCY, default 256 (~5.3 ms
 * at 48 kHz instead of PipeWire's 1024-frame default quantum); 0 disables
 * the request (no node.latency emitted). */
static int latency_frames(const char *envname)
{
    const char *e = getenv(envname);
    if (e && *e) {
        char *end = NULL;
        long v = strtol(e, &end, 10);
        if (end && !*end) {
            if (v == 0) return 0;
            if (v >= 32 && v <= 8192) return (int)v;
        }
    }
    return 256;
}

/* Escaped SPA string body, at most n bytes of s: a monitor tap prints the
 * sink name with the ".monitor" suffix dropped and must stay escaped. */
static void fprint_conf_body(const char *s, size_t n)
{
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); n-- > 0 && *p; ++p) {
        if (*p == '"' || *p == '\\') { putchar('\\'); putchar(*p); }
        else if (*p < 0x20 || *p == 0x7f) putchar(' ');
        else putchar(*p);
    }
}

static void print_conf_string(const char *s)
{
    putchar('"');
    fprint_conf_body(s, s ? strlen(s) : 0);
    putchar('"');
}

static void print_conf_string_n(const char *s, size_t n)
{
    putchar('"');
    fprint_conf_body(s, n);
    putchar('"');
}

/* A Pulse sink-monitor source name ("<sink>.monitor"). Such a node exists
 * only inside pipewire-pulse: the native graph has the sink's monitor port
 * to link to instead. */
static int ends_with_monitor(const char *s)
{
    size_t n = s ? strlen(s) : 0;
    return n > 8 && strcmp(s + n - 8, ".monitor") == 0;
}

static void emit_conf(const char *plugin, const char *target, const char *input)
{
    const char *pl = (plugin && *plugin) ? plugin : "";
    const int lat = latency_frames("HURUVERB_LATENCY");
    const int source_mode = input && *input && strcmp(input, "system") != 0;
    /* A sink monitor is a Pulse-layer name: nothing to point at in a graph
     * without pipewire-pulse. WirePlumber links a capture stream to a sink's
     * monitor ports only when the stream asks for the sink itself
     * (stream.capture.sink), so the suffix comes off and the flag goes on —
     * the same config then works with or without the Pulse layer. */
    const int monitor_tap = source_mode && ends_with_monitor(input);
    printf("# huruverb - PipeWire filter chain\n");
    if (lat > 0) printf("# node latency request: %d/48000 frames (~%.1f ms; $HURUVERB_LATENCY)\n", lat, lat * 1000.0 / 48000);
    if (source_mode) {
        printf("# input: source "); print_conf_string(input);
        printf(monitor_tap ? " (native sink monitor tap; no virtual sink)\n"
                           : " (capture target; no virtual sink)\n");
    }
    printf("# generated by huruverb --emit-conf\n\n");
    printf("context.modules = [\n");
    printf("    {   name = libpipewire-module-filter-chain\n");
    printf("        flags = [ nofail ]\n");
    printf("        args = {\n");
    printf("            node.description = \"huruverb reverb\"\n");
    printf("            media.name       = \"huruverb algorithmic reverb\"\n");
    printf("            filter.graph = {\n");
    printf("                nodes = [\n");
    printf("                    {\n");
    printf("                        type   = ladspa\n");
    printf("                        name   = verb\n");
    printf("                        plugin = \"%s\"\n", pl);
    printf("                        label  = huruverb_reverb\n");
    printf("                        control = {\n");
    printf("                            0 = 0\n"); /* Bypass = off */
    printf("                        }\n");
    printf("                    }\n");
    printf("                ]\n");
    printf("                inputs  = [ \"verb:Input L\" \"verb:Input R\" ]\n");
    printf("                outputs = [ \"verb:Output L\" \"verb:Output R\" ]\n");
    printf("            }\n");
    printf("            capture.props = {\n");
    if (source_mode) {
        printf("                node.name        = \"huruverb.capture\"\n");
        printf("                node.description = \"huruverb reverb\"\n");
        printf("                audio.channels   = 2\n");
        printf("                audio.position   = [ FL FR ]\n");
        if (lat > 0) printf("                node.latency     = \"%d/48000\"\n", lat);
        printf("                node.passive     = true\n");
        if (monitor_tap) printf("                stream.capture.sink = true\n");
        printf("                target.object    = ");
        /* A monitor tap targets the sink itself: its monitor ports are what
         * WirePlumber connects when stream.capture.sink is set. */
        if (monitor_tap) print_conf_string_n(input, strlen(input) - 8);
        else print_conf_string(input);
        printf("\n");
    } else {
        printf("                node.name        = \"huruverb.sink\"\n");
        printf("                node.description = \"huruverb reverb\"\n");
        printf("                media.class      = \"Audio/Sink\"\n");
        printf("                audio.channels   = 2\n");
        printf("                audio.position   = [ FL FR ]\n");
        if (lat > 0) printf("                node.latency     = \"%d/48000\"\n", lat);
        printf("                node.passive     = true\n");
    }
    printf("            }\n");
    printf("            playback.props = {\n");
    printf("                node.name    = \"huruverb.playback\"\n");
    if (lat > 0) printf("                node.latency = \"%d/48000\"\n", lat);
    printf("                node.passive = true\n");
    if (target && *target) printf("                node.target  = \"%s\"\n", target);
    printf("            }\n");
    printf("        }\n");
    printf("    }\n");
    printf("]\n");
}

static int process_raw(HvState *st, FILE *in, FILE *out, int ch)
{
    float buf[512 * 2];
    for (;;) {
        size_t got = fread(buf, sizeof(float), 512 * (size_t)ch, in);
        if (got == 0) break;
        int frames = (int)(got / (size_t)ch);
        if (frames <= 0) break;
        hv_process(st, buf, frames);
        if (fwrite(buf, sizeof(float), (size_t)frames * (size_t)ch, out) !=
            (size_t)frames * (size_t)ch)
            return -1;
    }
    return 0;
}

int main(int argc, char *argv[])
{
    const char *preset = NULL, *cfg = NULL;
    int raw = 0, show = 0, list = 0, fs = 48000, emit = 0;
    const char *plugin = NULL, *target = NULL, *input = NULL;
    const char *pos[4] = {0};
    int npos = 0;

    HvPreset p;
    hv_preset_default(&p);

    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--preset") && i + 1 < argc) preset = argv[++i];
        else if (!strcmp(argv[i], "--config") && i + 1 < argc) cfg = argv[++i];
    }
    if (preset || cfg) {
        char path[600];
        if (!cfg) {
            if (hv_preset_path(preset, path, sizeof(path)) != 0) {
                fprintf(stderr, "huruverb: preset '%s' not found\n", preset);
                return 1;
            }
            cfg = path;
        }
        char err[256] = "";
        if (hv_preset_parse_file(cfg, &p, err, sizeof(err)) != 0) {
            fprintf(stderr, "huruverb: %s\n", err);
            return 1;
        }
    }

    int nd = 0, np = 0;
    for (int i = 0; i < HV_MAX_BANDS; ++i)
        if (p.decay_eq[i].enabled) nd++;
    for (int i = 0; i < HV_MAX_BANDS; ++i)
        if (p.post_eq[i].enabled) np++;

    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--preset") || !strcmp(argv[i], "--config")) { i++; continue; }
        if (!strcmp(argv[i], "--style") && i + 1 < argc) {
            int s = hv_style_from_name(argv[++i]);
            if (s < 0) { fprintf(stderr, "huruverb: unknown style\n"); return 2; }
            p.style = s;
        } else if (!strcmp(argv[i], "--space") && i + 1 < argc) p.space = (float)atof(argv[++i]);
        else if ((!strcmp(argv[i], "--decay-rate") || !strcmp(argv[i], "--decay")) && i + 1 < argc)
            p.decay_rate = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--predelay") && i + 1 < argc) p.predelay_ms = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--character") && i + 1 < argc) p.character = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--thickness") && i + 1 < argc) p.thickness = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--distance") && i + 1 < argc) p.distance = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--brightness") && i + 1 < argc) p.brightness = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--width") && i + 1 < argc) p.width = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--ducking") && i + 1 < argc) p.ducking_db = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--freeze") && i + 1 < argc) p.freeze = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--mix") && i + 1 < argc) p.mix = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--in") && i + 1 < argc) p.input_db = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) p.output_db = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--gate") && i + 1 < argc) {
            p.gate_on = atoi(argv[++i]);
            if (i + 1 < argc && argv[i + 1][0] != '-') p.gate_hold_ms = (float)atof(argv[++i]);
        } else if (!strcmp(argv[i], "--decay-band") && i + 1 < argc) {
            char sh[32]; float fr = 1000, g = 0, q = 1;
            if (nd >= HV_MAX_BANDS || sscanf(argv[++i], "%31s %f %f %f", sh, &fr, &g, &q) < 1) {
                fprintf(stderr, "huruverb: bad --decay-band\n"); return 2;
            }
            const char *names[] = { "bell", "low_shelf", "high_shelf", "notch" };
            int si = -1;
            for (int k = 0; k < 4; ++k) if (!strcmp(names[k], sh)) si = k;
            if (si < 0) { fprintf(stderr, "huruverb: unknown decay band shape '%s'\n", sh); return 2; }
            HvDecayBand *b = &p.decay_eq[nd++];
            b->enabled = 1; b->shape = si; b->freq = fr; b->gain_db = g; b->q = q;
        } else if (!strcmp(argv[i], "--post-band") && i + 1 < argc) {
            char sh[32]; float fr = 1000, g = 0, q = 1;
            if (np >= HV_MAX_BANDS || sscanf(argv[++i], "%31s %f %f %f", sh, &fr, &g, &q) < 1) {
                fprintf(stderr, "huruverb: bad --post-band\n"); return 2;
            }
            const char *names[] = { "bell", "low_shelf", "high_shelf", "low_cut", "high_cut" };
            int si = -1;
            for (int k = 0; k < 5; ++k) if (!strcmp(names[k], sh)) si = k;
            if (si < 0) { fprintf(stderr, "huruverb: unknown post band shape '%s'\n", sh); return 2; }
            HvPostBand *b = &p.post_eq[np++];
            b->enabled = 1; b->shape = si; b->freq = fr; b->gain_db = g; b->q = q;
        } else if (!strcmp(argv[i], "--rate") && i + 1 < argc) {
            fs = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--raw")) raw = 1;
        else if (!strcmp(argv[i], "--emit-conf")) emit = 1;
        else if (!strcmp(argv[i], "--plugin") && i + 1 < argc) plugin = argv[++i];
        else if (!strcmp(argv[i], "--target") && i + 1 < argc) target = argv[++i];
        else if (!strcmp(argv[i], "--input") && i + 1 < argc) input = argv[++i];
        else if (!strcmp(argv[i], "--print-config")) show = 1;
        else if (!strcmp(argv[i], "--list-presets")) list = 1;
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(stdout); return 0; }
        else if (argv[i][0] == '-') { usage(stderr); return 2; }
        else if (npos < 4) pos[npos++] = argv[i];
        else { usage(stderr); return 2; }
    }
    if (list) { list_presets(); return 0; }
    if (emit) { emit_conf(plugin, target, input); return 0; }
    if (show) {
        hv_preset_clamp(&p);
        hv_preset_print(&p, print_line, NULL);
        return 0;
    }
    if (!raw && npos != 2) { usage(stderr); return 2; }

    hv_preset_clamp(&p);
    HvState st;
    hv_init(&st, fs, 2);
    hv_apply(&st, &p);

    if (raw) return process_raw(&st, stdin, stdout, 2) == 0 ? 0 : 1;

    char cmd[2048];
    snprintf(cmd, sizeof(cmd),
             "ffmpeg -v error -nostdin -i '%s' -f f32le -acodec pcm_f32le -ac 2 -ar %d -",
             pos[0], fs);
    FILE *pin = popen(cmd, "r");
    if (!pin) { fprintf(stderr, "huruverb: cannot start ffmpeg\n"); return 1; }
    snprintf(cmd, sizeof(cmd),
             "ffmpeg -v error -nostdin -y -f f32le -ar %d -ac 2 -i - '%s'",
             fs, pos[1]);
    FILE *pout = popen(cmd, "w");
    if (!pout) { pclose(pin); fprintf(stderr, "huruverb: cannot start ffmpeg\n"); return 1; }
    int rc = process_raw(&st, pin, pout, 2);
    if (pclose(pin) != 0) rc = -1;
    if (pclose(pout) != 0) rc = -1;
    return rc == 0 ? 0 : 1;
}
