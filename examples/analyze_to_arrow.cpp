/*
 * End-to-end: legacy analysis -> Arrow, schema v2, one stream per layer.
 *
 * Unlike arrow_v2_writer.cpp, which emits reference values transcribed from
 * screenshots, this runs libxkl-core over a real waveform and writes what the
 * ported algorithm actually computes. It is the proof that the chain
 *
 *     legacy algorithm -> our port -> Arrow emit -> client
 *
 * holds with no hand-copied numbers in the middle.
 *
 * Usage:
 *   analyze_to_arrow <wav> <outdir> [window_ms] [hop_ms]
 *
 * Writes:
 *   formants.lpc.v1.arrow      t0, n_peaks, freq_hz[8], amp_db[8]
 *   spectrum.lpc.v1.arrow      t0, values[noutchan]
 */
#include <arrow/api.h>
#include <arrow/io/api.h>
#include <arrow/ipc/api.h>

#include <cmath>
#include <cstdio>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

extern "C" {
#include "wavio.h"
void getspec(short *iwave, int type_spec);
void getform(void);

/* Analysis config (src/core/xkl_core_config.c) and outputs (legacy TUs). */
extern int srate[2], nwave;
extern int sizwin, halfwin, noutchan, nlpcoefs;
extern int fltr[];
extern int forfreq[], foramp[], nforfreq;
}

namespace {

constexpr int LPC_SPECT   = 3;    /* lspspec.c:66 */
constexpr int MAX_PEAKS   = 8;    /* lspformant.c: forfreq[8], MAX_INDEX */
constexpr int MAX_WIN_LPC = 256;  /* lsp.c:458 - beyond this getspec truncates */

struct Frame {
    int64_t          t0;         /* canonical samples */
    std::vector<int> freq;       /* signed; negative == hidden formant */
    std::vector<int> amp;
    std::vector<int> spectrum;   /* noutchan values */
};

std::shared_ptr<arrow::KeyValueMetadata> header(
    const std::string& wav, int rate, int64_t nsamples,
    double window_ms, double hop_ms,
    std::vector<std::pair<std::string, std::string>> extra) {
    std::vector<std::pair<std::string, std::string>> kv = {
        {"xkl.format.version",       "2"},
        {"xkl.source.uri",           "file://" + wav},
        {"xkl.source.capture_rate",  std::to_string(rate)},
        /* No embedded waveform layer: v2 references the PCM. Here the source
           is already at the analysis rate, so it is its own canonical PCM. */
        {"xkl.pcm.uri",              "file://" + wav},
        {"xkl.pcm.sample_rate",      std::to_string(rate)},
        {"xkl.pcm.encoding",         "pcm_s16le"},
        {"xkl.pcm.duration_samples", std::to_string(nsamples)},
        {"xkl.resampler",            "none/native-rate"},
        {"xkl.analysis.window_ms",   std::to_string(window_ms)},
        {"xkl.analysis.hop_ms",      std::to_string(hop_ms)},
        {"xkl.analysis.window_samples", std::to_string(sizwin)},
        {"xkl.analysis.lpc_order",   std::to_string(nlpcoefs)},
        {"xkl.producer",             "xkl-ws/libxkl-core (lspecto port)"},
    };
    kv.insert(kv.end(), extra.begin(), extra.end());
    std::vector<std::string> keys, values;
    for (auto& [k, v] : kv) { keys.push_back(k); values.push_back(v); }
    return arrow::key_value_metadata(keys, values);
}

arrow::Status WriteStream(const std::string& path,
                          const std::shared_ptr<arrow::Schema>& schema,
                          const std::shared_ptr<arrow::RecordBatch>& batch) {
    ARROW_ASSIGN_OR_RAISE(auto out, arrow::io::FileOutputStream::Open(path));
    ARROW_ASSIGN_OR_RAISE(auto w, arrow::ipc::MakeStreamWriter(out, schema));
    ARROW_RETURN_NOT_OK(w->WriteRecordBatch(*batch));
    ARROW_RETURN_NOT_OK(w->Close());
    return out->Close();
}

arrow::Status WriteFormants(const std::string& path,
                            const std::vector<Frame>& frames,
                            const std::shared_ptr<arrow::KeyValueMetadata>& md) {
    auto pool = arrow::default_memory_pool();
    arrow::Int64Builder t0_b(pool);
    arrow::Int32Builder n_b(pool);
    auto fv = std::make_shared<arrow::Int32Builder>(pool);
    auto av = std::make_shared<arrow::Int32Builder>(pool);
    arrow::FixedSizeListBuilder f_b(pool, fv, MAX_PEAKS);
    arrow::FixedSizeListBuilder a_b(pool, av, MAX_PEAKS);

    for (const auto& fr : frames) {
        ARROW_RETURN_NOT_OK(t0_b.Append(fr.t0));
        ARROW_RETURN_NOT_OK(n_b.Append(static_cast<int32_t>(fr.freq.size())));
        ARROW_RETURN_NOT_OK(f_b.Append());
        ARROW_RETURN_NOT_OK(a_b.Append());
        for (int i = 0; i < MAX_PEAKS; ++i) {
            const bool present = i < static_cast<int>(fr.freq.size());
            ARROW_RETURN_NOT_OK(fv->Append(present ? fr.freq[i] : 0));
            ARROW_RETURN_NOT_OK(av->Append(present ? fr.amp[i]  : 0));
        }
    }
    std::shared_ptr<arrow::Array> t0, n, f, a;
    ARROW_RETURN_NOT_OK(t0_b.Finish(&t0));
    ARROW_RETURN_NOT_OK(n_b.Finish(&n));
    ARROW_RETURN_NOT_OK(f_b.Finish(&f));
    ARROW_RETURN_NOT_OK(a_b.Finish(&a));

    auto schema = arrow::schema(
        {arrow::field("t0", arrow::int64()),
         arrow::field("n_peaks", arrow::int32()),
         arrow::field("freq_hz", arrow::fixed_size_list(arrow::int32(), MAX_PEAKS)),
         arrow::field("amp_db",  arrow::fixed_size_list(arrow::int32(), MAX_PEAKS))},
        md);
    auto batch = arrow::RecordBatch::Make(schema, frames.size(), {t0, n, f, a});
    return WriteStream(path, schema, batch);
}

arrow::Status WriteSpectrum(const std::string& path,
                            const std::vector<Frame>& frames, int nchan,
                            const std::shared_ptr<arrow::KeyValueMetadata>& md) {
    auto pool = arrow::default_memory_pool();
    arrow::Int64Builder t0_b(pool);
    auto vv = std::make_shared<arrow::Int32Builder>(pool);
    arrow::FixedSizeListBuilder v_b(pool, vv, nchan);

    for (const auto& fr : frames) {
        ARROW_RETURN_NOT_OK(t0_b.Append(fr.t0));
        ARROW_RETURN_NOT_OK(v_b.Append());
        for (int i = 0; i < nchan; ++i)
            ARROW_RETURN_NOT_OK(vv->Append(fr.spectrum[i]));
    }
    std::shared_ptr<arrow::Array> t0, v;
    ARROW_RETURN_NOT_OK(t0_b.Finish(&t0));
    ARROW_RETURN_NOT_OK(v_b.Finish(&v));

    auto schema = arrow::schema(
        {arrow::field("t0", arrow::int64()),
         arrow::field("values", arrow::fixed_size_list(arrow::int32(), nchan))},
        md);
    auto batch = arrow::RecordBatch::Make(schema, frames.size(), {t0, v});
    return WriteStream(path, schema, batch);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: " << argv[0]
                  << " <wav> <outdir> [window_ms] [hop_ms]\n";
        return 2;
    }
    const std::string wav = argv[1], outdir = argv[2];
    const double window_ms = (argc > 3) ? std::atof(argv[3]) : 16.0;
    const double hop_ms    = (argc > 4) ? std::atof(argv[4]) : 10.0;

    float rate = 0.0f;
    int nsamples = 0;
    short* wave = getWavWaveform(const_cast<char*>(wav.c_str()), &rate, &nsamples, 0);
    if (!wave) { std::cerr << "cannot read " << wav << "\n"; return 1; }

    nwave = 0;
    srate[nwave] = static_cast<int>(rate);
    halfwin = 0;

    sizwin = static_cast<int>(window_ms * srate[nwave] / 1000.0 + 0.5);
    if (sizwin > MAX_WIN_LPC) {
        std::cerr << "note: " << sizwin << " samples (" << window_ms
                  << " ms) exceeds the " << MAX_WIN_LPC
                  << "-sample LPC limit; clamping (lsp.c:458)\n";
        sizwin = MAX_WIN_LPC;
    }
    const int sizhalfwin = sizwin >> 1;
    const int hop = static_cast<int>(hop_ms * srate[nwave] / 1000.0 + 0.5);
    if (hop <= 0) { std::cerr << "hop too small\n"; return 2; }

    std::vector<Frame> frames;
    for (int nw = 0; nw < nsamples; nw += hop) {
        if (nw < sizhalfwin || nw > nsamples - sizhalfwin) continue;
        getspec(&wave[nw - sizhalfwin], LPC_SPECT);
        getform();

        Frame fr;
        fr.t0 = nw;
        for (int i = 0; i < nforfreq && i < MAX_PEAKS; ++i) {
            fr.freq.push_back(forfreq[i]);   /* sign preserved: hidden marker */
            fr.amp.push_back(foramp[i]);
        }
        fr.spectrum.assign(fltr, fltr + noutchan);
        frames.push_back(std::move(fr));
    }
    free(wave);

    if (frames.empty()) { std::cerr << "no frames produced\n"; return 1; }

    auto md_f = header(wav, srate[nwave], nsamples, window_ms, hop_ms,
                       {{"layers.formants", "formants.lpc.v1"},
                        {"types.formants.lpc.v1", "/parameters/formants.lpc.yaml"},
                        {"xkl.layer.note",
                         "freq_hz < 0 marks a hidden formant; n_peaks is "
                         "authoritative, slots beyond it are 0."}});
    auto md_s = header(wav, srate[nwave], nsamples, window_ms, hop_ms,
                       {{"layers.spectrum", "spectrum.lpc.v1"},
                        {"types.spectrum.lpc.v1", "/parameters/spectrum.lpc.yaml"},
                        {"xkl.layer.units.values", "dB x 10"}});

    if (auto st = WriteFormants(outdir + "/formants.lpc.v1.arrow", frames, md_f); !st.ok()) {
        std::cerr << "formants: " << st.ToString() << "\n"; return 1;
    }
    if (auto st = WriteSpectrum(outdir + "/spectrum.lpc.v1.arrow", frames, noutchan, md_s); !st.ok()) {
        std::cerr << "spectrum: " << st.ToString() << "\n"; return 1;
    }

    std::cout << wav << ": " << nsamples << " samples @ " << srate[nwave] << " Hz\n"
              << "  window " << sizwin << " samples (" << window_ms << " ms), hop "
              << hop << " samples (" << hop_ms << " ms)\n"
              << "  wrote " << frames.size() << " frames to " << outdir << "/\n"
              << "    formants.lpc.v1.arrow\n"
              << "    spectrum.lpc.v1.arrow  (" << noutchan << " channels)\n";
    return 0;
}
