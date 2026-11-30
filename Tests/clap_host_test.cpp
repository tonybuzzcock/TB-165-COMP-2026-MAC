// clap_host_test.cpp
// A minimal CLAP host: loads the built plugin binary, then checks the
// descriptor, parameters, text conversion, processing, automation events,
// state save/restore, latency and tail.
//
//   clap_host_test <path to the .clap binary>
// On macOS pass the binary inside the bundle:
//   "TB 165 Comp.clap/Contents/MacOS/TB 165 Comp"

#include <clap/clap.h>

#include "Params.h"
#include "Comp165.h"

#include <dlfcn.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <algorithm>
#include <string>
#include <vector>

static int failures = 0;
static void check (bool ok, const char* what)
{
    std::printf ("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (! ok) ++failures;
}

// ---- Host ----
static int flushRequests = 0, rescans = 0;
static void hpRescan (const clap_host_t*, clap_param_rescan_flags) { ++rescans; }
static void hpClear (const clap_host_t*, clap_id, clap_param_clear_flags) {}
static void hpRequestFlush (const clap_host_t*) { ++flushRequests; }
static const clap_host_params_t hostParams = { hpRescan, hpClear, hpRequestFlush };

static const void* hGetExt (const clap_host_t*, const char* id)
{
    return ! std::strcmp (id, CLAP_EXT_PARAMS) ? &hostParams : nullptr;
}
static void hNoop (const clap_host_t*) {}
static const clap_host_t host = { CLAP_VERSION_INIT, nullptr, "clap_host_test", "TB", "", "1.0",
                                  hGetExt, hNoop, hNoop, hNoop };

// ---- Event lists ----
struct InEvents
{
    std::vector<clap_event_param_value_t> ev;
    clap_input_events_t list;
    InEvents() { list.ctx = this; list.size = &sSize; list.get = &sGet; }
    static uint32_t sSize (const clap_input_events_t* l) { return (uint32_t) ((InEvents*) l->ctx)->ev.size(); }
    static const clap_event_header_t* sGet (const clap_input_events_t* l, uint32_t i) { return &((InEvents*) l->ctx)->ev[i].header; }
    void add (clap_id id, double v)
    {
        clap_event_param_value_t e;
        std::memset (&e, 0, sizeof (e));
        e.header.size = sizeof (e); e.header.space_id = CLAP_CORE_EVENT_SPACE_ID; e.header.type = CLAP_EVENT_PARAM_VALUE;
        e.param_id = id; e.note_id = -1; e.port_index = -1; e.channel = -1; e.key = -1; e.value = v;
        ev.push_back (e);
    }
};

struct OutEvents
{
    int values = 0, begins = 0, ends = 0;
    clap_output_events_t list;
    OutEvents() { list.ctx = this; list.try_push = &sPush; }
    static bool sPush (const clap_output_events_t* l, const clap_event_header_t* h)
    {
        OutEvents* o = (OutEvents*) l->ctx;
        if (h->type == CLAP_EVENT_PARAM_VALUE) ++o->values;
        if (h->type == CLAP_EVENT_PARAM_GESTURE_BEGIN) ++o->begins;
        if (h->type == CLAP_EVENT_PARAM_GESTURE_END) ++o->ends;
        return true;
    }
};

// ---- Streams ----
struct OStream { std::string data; clap_ostream_t s; OStream() { s.ctx = this; s.write = &w; }
    static int64_t w (const clap_ostream_t* st, const void* b, uint64_t n) { ((OStream*) st->ctx)->data.append ((const char*) b, (size_t) n); return (int64_t) n; } };
struct IStream { std::string data; size_t pos = 0; clap_istream_t s; IStream() { s.ctx = this; s.read = &r; }
    static int64_t r (const clap_istream_t* st, void* b, uint64_t n)
    {
        IStream* is = (IStream*) st->ctx;
        // Hand the data over a few bytes at a time to prove partial reads work
        size_t k = std::min ((size_t) n, std::min ((size_t) 37, is->data.size() - is->pos));
        std::memcpy (b, is->data.data() + is->pos, k); is->pos += k; return (int64_t) k;
    } };

static bool finite (const std::vector<float>& x, float lim)
{
    for (size_t i = 0; i < x.size(); ++i) if (! (x[i] == x[i]) || std::fabs (x[i]) > lim) return false;
    return true;
}

// Run audio through the plugin in blocks.
static void run (const clap_plugin_t* p, std::vector<float>& l, std::vector<float>& r,
                 std::vector<float>& ol, std::vector<float>& orr, uint32_t block,
                 InEvents* in = nullptr, OutEvents* out = nullptr)
{
    InEvents emptyIn; OutEvents sink;
    for (size_t pos = 0; pos < l.size(); pos += block)
    {
        const uint32_t n = (uint32_t) std::min ((size_t) block, l.size() - pos);
        float* ins[2] = { &l[pos], &r[pos] };
        float* outs[2] = { &ol[pos], &orr[pos] };
        clap_audio_buffer_t ib; std::memset (&ib, 0, sizeof (ib)); ib.data32 = ins; ib.channel_count = 2;
        clap_audio_buffer_t ob; std::memset (&ob, 0, sizeof (ob)); ob.data32 = outs; ob.channel_count = 2;
        clap_process_t pr; std::memset (&pr, 0, sizeof (pr));
        pr.steady_time = -1; pr.frames_count = n;
        pr.audio_inputs = &ib; pr.audio_inputs_count = 1;
        pr.audio_outputs = &ob; pr.audio_outputs_count = 1;
        pr.in_events = (in && pos == 0) ? &in->list : &emptyIn.list;
        pr.out_events = out ? &out->list : &sink.list;
        p->process (p, &pr);
    }
}

int main (int argc, char** argv)
{
    if (argc < 2) { std::printf ("usage: %s <plugin binary>\n", argv[0]); return 2; }
    std::printf ("Loading %s\n", argv[1]);
    void* lib = dlopen (argv[1], RTLD_NOW | RTLD_LOCAL);
    if (! lib) { std::printf ("dlopen failed: %s\n", dlerror()); return 1; }
    const clap_plugin_entry_t* entry = (const clap_plugin_entry_t*) dlsym (lib, "clap_entry");
    check (entry != nullptr, "exports clap_entry");
    if (! entry) return 1;
    check (entry->init (argv[1]), "entry init");
    const clap_plugin_factory_t* f = (const clap_plugin_factory_t*) entry->get_factory (CLAP_PLUGIN_FACTORY_ID);
    check (f && f->get_plugin_count (f) == 1, "one plugin in the factory");
    const clap_plugin_descriptor_t* d = f->get_plugin_descriptor (f, 0);
    std::printf ("  %s by %s, id %s, version %s\n", d->name, d->vendor, d->id, d->version);
    check (! std::strcmp (d->name, "TB 165 Comp"), "plugin name");

    const clap_plugin_t* p = f->create_plugin (f, &host, d->id);
    check (p && p->init (p), "create and init");
    if (! p) return 1;

    using namespace tb165;
    std::printf ("\nParameters\n");
    const clap_plugin_params_t* pp = (const clap_plugin_params_t*) p->get_extension (p, CLAP_EXT_PARAMS);
    check (pp && pp->count (p) == kNumParams && kNumParams == 15, "15 parameters");
    const char* order[kNumParams] = { "Threshold", "Compression", "Attack", "Release", "Auto", "Stop Level", "Output Gain", "Meter",
                                      "Sidechain", "Sidechain Low", "Sidechain Mid", "Sidechain High", "Dry / Wet", "Mode", "Bypass" };
    bool namesOk = true, defaultsOk = true;
    for (uint32_t i = 0; i < pp->count (p); ++i)
    {
        clap_param_info_t info;
        pp->get_info (p, i, &info);
        double v = -1; pp->get_value (p, info.id, &v);
        char txt[64] = { 0 }; pp->value_to_text (p, info.id, v, txt, sizeof (txt));
        std::printf ("  %-10s %-12s = %-16s (%.2f, %g..%g%s)\n", info.name, info.module, txt, v, info.min_value, info.max_value,
                     (info.flags & CLAP_PARAM_IS_STEPPED) ? ", stepped" : "");
        if (std::strcmp (info.name, order[i]) != 0) namesOk = false;
        if (std::fabs (v - info.default_value) > 1e-6) defaultsOk = false;
    }
    check (namesOk, "parameters in front-panel order");
    check (defaultsOk, "values start at their defaults");
    double tv = 0;
    check (pp->text_to_value (p, kThreshold, "-20", &tv) && std::fabs (Comp165::thresholdDb (tv) + 20.0) < 1e-6, "text '-20' -> THRESHOLD -20 dB");
    check (pp->text_to_value (p, kRatio, "4:1", &tv) && std::fabs (Comp165::ratioOf (tv) - 4.0) < 1e-6, "text '4:1' -> COMPRESSION 4:1");
    check (pp->text_to_value (p, kRatio, "inf", &tv) && tv == 1.0, "text 'inf' -> COMPRESSION infinity");
    check (pp->text_to_value (p, kAttack, "10", &tv) && std::fabs (Comp165::attackDbPerMs (tv) - 10.0) < 1e-6, "text '10' -> ATTACK 10 dB/ms");
    check (pp->text_to_value (p, kRelease, "100 dB/s", &tv) && std::fabs (Comp165::releaseDbPerS (tv) - 100.0) < 1e-6, "text '100 dB/s' -> RELEASE 100");
    check (pp->text_to_value (p, kStopLevel, "off", &tv) && tv == 1.0, "text 'off' -> PeakStop out");
    check (pp->text_to_value (p, kStopLevel, "+10", &tv) && std::fabs (Comp165::peakStopDbm (tv) - 10.0) < 1e-6, "text '+10' -> STOP LEVEL +10");
    check (pp->text_to_value (p, kOutput, "-6", &tv) && std::fabs (Comp165::outputDb (tv) + 6.0) < 1e-6, "text '-6' -> OUTPUT GAIN -6");
    check (pp->text_to_value (p, kAuto, "manual", &tv) && tv == 0.0, "text 'manual' -> AUTO out");
    check (pp->text_to_value (p, kMeterSel, "gain change", &tv) && tv == 2.0, "text 'gain change' -> METER GAIN CHANGE");
    check (pp->text_to_value (p, kScIn, "internal", &tv) && tv == 1.0, "text 'internal' -> SIDECHAIN INTERNAL");
    check (pp->text_to_value (p, kScLow, "25", &tv) && std::fabs (tv - 0.25) < 1e-9, "text '25' -> LOW 25");
    check (pp->text_to_value (p, kModeSel, "dual mono", &tv) && tv == 2.0, "text 'dual mono' -> MODE DUAL");
    char txt[32];
    pp->value_to_text (p, kThreshold, 0.6, txt, sizeof (txt));
    check (! std::strcmp (txt, "-10.0 dB"), "THRESHOLD reads -10.0 dB by default");
    pp->value_to_text (p, kRatio, 1.0, txt, sizeof (txt));
    check (! std::strcmp (txt, "inf:1"), "COMPRESSION reads inf:1 fully up");
    pp->value_to_text (p, kStopLevel, 1.0, txt, sizeof (txt));
    check (! std::strcmp (txt, "Off"), "STOP LEVEL reads Off at +24");
    pp->value_to_text (p, kMix, 1.0, txt, sizeof (txt));
    check (! std::strcmp (txt, "100 % wet"), "DRY / WET reads 100 % wet");
    // Every knob's text reads back to the same text (as clap-validator checks)
    {
        bool ok = true;
        for (int i = 0; i < kNumParams; ++i)
        {
            clap_param_info_t inf; pp->get_info (p, (uint32_t) i, &inf);
            for (int k = 0; k <= 200; ++k)
            {
                const double v = inf.min_value + (inf.max_value - inf.min_value) * k / 200.0;
                char t1[64] = { 0 }, t2[64] = { 0 }; double back = -1;
                pp->value_to_text (p, inf.id, v, t1, sizeof (t1));
                if (! pp->text_to_value (p, inf.id, t1, &back)) { ok = false; std::printf ("  no read-back for %s '%s'\n", inf.name, t1); break; }
                pp->value_to_text (p, inf.id, back, t2, sizeof (t2));
                if (std::strcmp (t1, t2)) { ok = false; std::printf ("  %s: '%s' read back as '%s'\n", inf.name, t1, t2); break; }
            }
        }
        check (ok, "text reads back the same for every parameter across its range");
    }
    {
        clap_param_info_t mi; pp->get_info (p, kModeSel, &mi);
        clap_param_info_t ai; pp->get_info (p, kAuto, &ai);
        check (mi.max_value == 2.0 && (mi.flags & CLAP_PARAM_IS_STEPPED) && ai.max_value == 1.0 && (ai.flags & CLAP_PARAM_IS_STEPPED),
               "Mode is stepped 0..2, Auto 0..1");
    }

    std::printf ("\nAudio\n");
    const clap_plugin_audio_ports_t* ap = (const clap_plugin_audio_ports_t*) p->get_extension (p, CLAP_EXT_AUDIO_PORTS);
    clap_audio_port_info_t pi;
    check (ap && ap->count (p, true) == 1 && ap->count (p, false) == 1 && ap->get (p, 0, false, &pi) && pi.channel_count == 2,
           "one stereo input and output");
    const clap_plugin_latency_t* lat = (const clap_plugin_latency_t*) p->get_extension (p, CLAP_EXT_LATENCY);
    const clap_plugin_tail_t* tail = (const clap_plugin_tail_t*) p->get_extension (p, CLAP_EXT_TAIL);
    check (p->activate (p, 44100.0, 1, 4096), "activate at 44.1 kHz");
    p->start_processing (p);
    const int L = Comp165::latencySamples();
    check (lat && lat->get (p) == (uint32_t) L && L > 0, "reports the oversampler's latency");
    check (tail && tail->get (p) > (uint32_t) L, "reports a tail");

    const int sr = 44100;
    std::vector<float> l (sr), r (sr), ol (sr), orr (sr);
    for (int i = 0; i < sr; ++i) l[i] = r[i] = (float) (0.2 * std::sin (2.0 * 3.14159265358979 * 196.0 * i / sr));

    // Reference: the DSP core directly, same settings as the defaults
    {
        Comp165* ref = new Comp165();
        ref->setThreshold (kDefaults[kThreshold]); ref->setRatio (kDefaults[kRatio]);
        ref->setAttack (kDefaults[kAttack]); ref->setRelease (kDefaults[kRelease]);
        ref->setAuto (isOn (kDefaults[kAuto])); ref->setPeakStop (kDefaults[kStopLevel]);
        ref->setOutput (kDefaults[kOutput]); ref->setSidechain (isOn (kDefaults[kScIn]));
        ref->setScLow (kDefaults[kScLow]); ref->setScMid (kDefaults[kScMid]); ref->setScHigh (kDefaults[kScHigh]);
        ref->setMix (kDefaults[kMix]);
        ref->setMode (stepIndex (kDefaults[kModeSel], kModeCount));
        ref->prepare (sr);
        std::vector<float> refOut (sr), refOutR (sr);
        ref->process (&l[0], &r[0], &refOut[0], &refOutR[0], sr);
        delete ref;

        const std::clock_t t0 = std::clock();
        run (p, l, r, ol, orr, 512);
        const double secs = (double) (std::clock() - t0) / CLOCKS_PER_SEC;
        float pk = 0, lr = 0; double diff = 0;
        for (int i = 0; i < sr; ++i)
        {
            pk = std::max (pk, std::fabs (ol[i]));
            lr = std::max (lr, std::fabs (ol[i] - orr[i]));
            diff = std::max (diff, (double) std::fabs (ol[i] - refOut[i]));
        }
        std::printf ("  peak %.3f, max diff vs DSP core %.2g, CPU %.1f%% of one core\n", pk, diff, 100.0 * secs);
        check (pk > 0.02 && finite (ol, 10.0f), "produces output");
        check (diff < 1e-6, "matches the DSP core sample for sample (same as the 10.8.5 build)");
        check (lr == 0.0f, "a mono source gives identical sides");
    }

    // Latency: an impulse comes out L samples later (1:1: a plain line amp)
    {
        InEvents in; in.add (kRatio, 0.0);
        std::vector<float> a (4096, 0.0f), b (4096, 0.0f), oa (4096), ob (4096);
        run (p, a, b, oa, ob, 512, &in);
        a[100] = b[100] = 0.1f;
        run (p, a, b, oa, ob, 512);
        int at = 0; float best = 0;
        for (int i = 0; i < 4096; ++i) if (std::fabs (oa[i]) > best) { best = std::fabs (oa[i]); at = i; }
        std::printf ("  impulse in at 100, out at %d (latency %d)\n", at, L);
        check (std::abs (at - 100 - L) <= 2, "reported latency matches the signal delay");
        InEvents back; back.add (kRatio, kDefaults[kRatio]);
        run (p, a, b, oa, ob, 512, &back);
    }

    // MODE: DUAL MONO keeps the sides apart, STEREO links the reduction, MONO is one unit on both sides
    {
        std::vector<float> a (sr), b (sr), oa (sr), ob (sr);
        for (int i = 0; i < sr; ++i)
        {
            a[i] = (float) (0.5 * std::sin (2.0 * 3.14159265358979 * 330.0 * i / sr));
            b[i] = (float) (0.01 * std::sin (2.0 * 3.14159265358979 * 440.0 * i / sr));
        }
        InEvents dual; dual.add (kThreshold, 0.3); dual.add (kRatio, 1.0); dual.add (kModeSel, 2.0);
        run (p, a, b, oa, ob, 256, &dual);
        float rd = 0; for (int i = sr / 2; i < sr; ++i) rd = std::max (rd, std::fabs (ob[i]));
        InEvents st; st.add (kModeSel, 1.0);
        run (p, a, b, oa, ob, 256, &st);
        float rs = 0; for (int i = sr / 2; i < sr; ++i) rs = std::max (rs, std::fabs (ob[i]));
        std::printf ("  quiet right side: DUAL %.4f, STEREO %.4f\n", rd, rs);
        check (rd > 0.0f && rs < 0.5f * rd, "STEREO: the hot side pulls the other down; DUAL MONO leaves it alone");
        InEvents mono; mono.add (kModeSel, 0.0);
        run (p, a, b, oa, ob, 256, &mono);
        float dd = 0; for (int i = 0; i < sr; ++i) dd = std::max (dd, std::fabs (oa[i] - ob[i]));
        check (dd == 0.0f, "MONO: the same on both sides");
        InEvents back; back.add (kModeSel, 1.0); back.add (kThreshold, kDefaults[kThreshold]); back.add (kRatio, kDefaults[kRatio]);
        run (p, a, b, oa, ob, 256, &back);
    }

    run (p, l, r, l, r, 64);
    check (finite (l, 10.0f) && finite (r, 10.0f), "in-place buffers");
    for (int i = 0; i < sr; ++i) l[i] = r[i] = (float) (0.2 * std::sin (2.0 * 3.14159265358979 * 196.0 * i / sr));

    std::printf ("\nBypass (this plugin only)\n");
    {
        clap_param_info_t bi; pp->get_info (p, kBypass, &bi);
        check ((bi.flags & CLAP_PARAM_IS_STEPPED) && ! (bi.flags & CLAP_PARAM_IS_BYPASS), "Bypass is the plugin's own switch, not the host's bypass");
        char bt[32]; double bv = -1;
        pp->value_to_text (p, kBypass, 1.0, bt, sizeof (bt));
        check (! std::strcmp (bt, "Bypass") && pp->text_to_value (p, kBypass, "In", &bv) && bv == 0.0, "Bypass reads Bypass / In");
        InEvents on; on.add (kOutput, 0.75); on.add (kBypass, 1.0);
        std::vector<float> a (l), b (r), oa (sr), ob (sr);
        run (p, a, b, oa, ob, 512, &on);
        bool exact = true;
        for (int i = sr / 4; i < sr; ++i) if (oa[i] != a[i - L] || ob[i] != b[i - L]) exact = false;
        check (exact, "Bypass passes the input bit for bit, delayed by the latency");
        std::vector<float> ia (l), ib2 (r);
        run (p, ia, ib2, ia, ib2, 37);
        bool exact2 = true;
        for (int i = sr / 4; i < sr; ++i) if (ia[i] != l[i - L] || ib2[i] != r[i - L]) exact2 = false;
        check (exact2, "and in place with odd block sizes");
        InEvents off; off.add (kBypass, 0.0);
        run (p, a, b, oa, ob, 512, &off);
        double d = 0;
        for (int i = sr / 4; i < sr; ++i) d += std::fabs (oa[i] - a[i - L]);
        check (d > 1.0, "effect back in after Bypass");
        InEvents back; back.add (kOutput, kDefaults[kOutput]);
        run (p, a, b, oa, ob, 512, &back);
    }

    std::printf ("\nSidechain unit and DRY / WET\n");
    {
        std::vector<float> a (sr), b (sr), oa (sr), ob (sr);
        for (int i = 0; i < sr; ++i) a[i] = b[i] = (float) (0.3 * std::sin (2.0 * 3.14159265358979 * 80.0 * i / sr));
        auto level = [&] (InEvents* ev) {
            run (p, a, b, oa, ob, 512, ev);
            double e = 0; for (int i = sr / 2; i < sr; ++i) e += (double) oa[i] * oa[i];
            return 10.0 * std::log10 (e / (sr / 2));
        };
        InEvents off; off.add (kThreshold, 0.4); off.add (kRatio, 0.75);
        const double lOff = level (&off);
        InEvents noLow; noLow.add (kScIn, 1.0); noLow.add (kScLow, 0.0);
        const double lNoLow = level (&noLow);
        std::printf ("  80 Hz out: SIDECHAIN OFF %.2f dB, INTERNAL with LOW 0 %.2f dB\n", lOff, lNoLow);
        check (lNoLow > lOff + 3.0, "SIDECHAIN INTERNAL, LOW 0: the bass no longer drives the compressor");
        InEvents dry; dry.add (kScIn, 0.0); dry.add (kScLow, 0.5); dry.add (kMix, 0.0);
        const double lDry = level (&dry);
        check (lDry > lOff + 3.0, "DRY / WET at DRY: the uncompressed signal");
        InEvents back; back.add (kMix, 1.0); back.add (kThreshold, kDefaults[kThreshold]); back.add (kRatio, kDefaults[kRatio]);
        level (&back);
    }

    std::printf ("\nAutomation\n");
    {
        InEvents in; in.add (kThreshold, 0.9); in.add (kRelease, 0.2); in.add (kModeSel, 2.0);
        std::vector<float> a (4096, 0.1f), b (4096, 0.1f), oa (4096), ob (4096);
        run (p, a, b, oa, ob, 512, &in);
        double v;
        pp->get_value (p, kThreshold, &v);  check (std::fabs (v - 0.9) < 1e-6, "host automation sets THRESHOLD");
        pp->get_value (p, kModeSel, &v);  check (v == 2.0, "host automation sets MODE");
        check (finite (oa, 10.0f), "output stays finite while automated");
        // Every control swept while playing
        std::vector<float> c (sr), cr (sr), oc (sr), ocr (sr);
        for (int i = 0; i < sr; ++i) c[i] = cr[i] = (float) (0.3 * std::sin (2.0 * 3.14159265358979 * 110.0 * i / sr));
        bool ok = true;
        for (size_t pos = 0; pos < c.size(); pos += 64)
        {
            InEvents e;
            const double t = (double) pos / c.size();
            for (int k = 0; k < kNumParams; ++k) { clap_param_info_t inf; pp->get_info (p, (uint32_t) k, &inf); e.add ((clap_id) k, inf.max_value * (0.5 + 0.5 * std::sin (6.2831853 * (k + 1) * t))); }
            std::vector<float> a1 (c.begin() + pos, c.begin() + std::min (c.size(), pos + 64));
            std::vector<float> a2 (a1), o1 (a1.size()), o2 (a1.size());
            run (p, a1, a2, o1, o2, 64, &e);
            if (! finite (o1, 100.0f)) ok = false;
        }
        check (ok, "all parameters automated together");
    }

    std::printf ("\nState\n");
    {
        const clap_plugin_state_t* st = (const clap_plugin_state_t*) p->get_extension (p, CLAP_EXT_STATE);
        InEvents set; set.add (kThreshold, 0.9); set.add (kRelease, 0.2); set.add (kModeSel, 0.0);
        std::vector<float> a0 (512, 0.0f), b0 (512, 0.0f), oa0 (512), ob0 (512);
        run (p, a0, b0, oa0, ob0, 512, &set);
        OStream os;
        check (st && st->save (p, &os.s) && os.data.size() > 20, "saves state");
        InEvents in; in.add (kThreshold, 0.1); in.add (kModeSel, 2.0); in.add (kRelease, 0.8);
        std::vector<float> a (512, 0.0f), b (512, 0.0f), oa (512), ob (512);
        run (p, a, b, oa, ob, 512, &in);
        IStream is; is.data = os.data;
        rescans = 0;
        check (st->load (p, &is.s), "loads state");
        double g, t, su;
        pp->get_value (p, kThreshold, &g); pp->get_value (p, kModeSel, &t); pp->get_value (p, kRelease, &su);
        check (std::fabs (g - 0.9) < 1e-6 && t == 0.0 && std::fabs (su - 0.2) < 1e-6, "state restores every value");
        check (rescans > 0, "host is told to re-read the values");
        IStream junk; junk.data = "not a state";
        check (! st->load (p, &junk.s), "rejects foreign data");
        InEvents on;
        for (int k = 0; k < kNumParams; ++k)
        {
            clap_param_info_t inf; pp->get_info (p, (uint32_t) k, &inf);
            on.add ((clap_id) k, inf.default_value);
        }
        run (p, a, b, oa, ob, 512, &on);
    }

    std::printf ("\nFlush while stopped\n");
    {
        p->stop_processing (p);
        InEvents in; in.add (kOutput, 0.25);
        OutEvents out;
        pp->flush (p, &in.list, &out.list);
        double v; pp->get_value (p, kOutput, &v);
        check (std::fabs (v - 0.25) < 1e-6, "flush applies host changes without audio running");
    }

    std::printf ("\nSample-rate change to 96 kHz\n");
    p->deactivate (p);
    check (p->activate (p, 96000.0, 1, 4096), "re-activate at 96 kHz");
    p->start_processing (p);
    {
        std::vector<float> a (96000), b (96000), oa (96000), ob (96000);
        for (int i = 0; i < 96000; ++i) { a[i] = (float) (0.2 * std::sin (2.0 * 3.14159265358979 * 196.0 * i / 96000)); b[i] = 0.5f * a[i]; }
        run (p, a, b, oa, ob, 1024);
        check (finite (oa, 10.0f) && finite (ob, 10.0f), "runs at 96 kHz");
    }
    // Silence settles to the noise floor
    {
        InEvents in; in.add (kOutput, 0.5);
        std::vector<float> z (96000 * 4, 0.0f), z2 (96000 * 4, 0.0f), oa (96000 * 4), ob (96000 * 4);
        run (p, z, z2, oa, ob, 1024, &in);
        float t = 0; for (size_t i = 96000 * 3; i < oa.size(); ++i) t = std::max (t, std::fabs (oa[i]));
        std::printf ("  residual after 3 s of silence: %.2g\n", t);
        check (t < 1e-6f, "silence settles to silence");
    }

    p->stop_processing (p);
    p->deactivate (p);
    p->destroy (p);
    entry->deinit();
    check (true, "destroy and deinit");
    dlclose (lib);

    std::printf ("\n%s (%d failure%s)\n", failures ? "FAILED" : "ALL CLAP HOST CHECKS PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
