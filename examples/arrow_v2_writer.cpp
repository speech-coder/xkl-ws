/*
 * Schema v2, one stream per layer - a minimal working writer.
 *
 * Writes three layers of one utterance as three separate Arrow IPC streams,
 * using the real reference readings from tests/fixtures/golden-motif-xkl.json
 * (xkl-caldo-ghiaccio.wav, 16 kHz, five time points).
 *
 *   formants.lpc.klatt_v1.arrow   t0, n_peaks, freq_hz[8], amp_db[8]
 *   pitch.acf.v1.arrow            t0, f0_hz, rms_db
 *   annotation.words.v1.arrow     t0, text
 *
 * The point of three layers is that they have three genuinely different
 * shapes - a fixed-size matrix, plain scalars, and variable-length text. That
 * is exactly why they cannot share one Arrow schema (see docs §0), and so why
 * v2 gives each layer its own stream (§V2.4).
 *
 * Build:  cmake -S . -B build -DXKL_WS_BUILD_ARROW_EXAMPLE=ON
 *         cmake --build build --target arrow_v2_writer
 * Run:    ./build/arrow_v2_writer /tmp/xkl-example
 * Read:   python3 examples/read_layers.py /tmp/xkl-example
 */
#include <arrow/api.h>
#include <arrow/io/api.h>
#include <arrow/ipc/api.h>

#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr int SAMPLE_RATE = 16000;
constexpr int MAX_PEAKS   = 8;   // lspformant.c: forfreq[8] / foramp[8], MAX_INDEX

int64_t ms_to_samples(double ms) {
    return static_cast<int64_t>(ms * SAMPLE_RATE / 1000.0 + 0.5);
}

/* One reference reading, transcribed from the Motif application. A negative
   frequency marks a *hidden* formant (lspformant.c:137); the UI shows it as a
   '*' prefix. f0 == 0 means no pitch detected - a real reading, not a null. */
struct Reading {
    double               t_ms;
    int                  f0_hz;
    int                  rms_db;
    std::vector<int>     freq;   // signed: negative == hidden
    std::vector<int>     amp;
};

const std::vector<Reading> kReadings = {
    {836.94,   0, 65, {172, 594, 1727, -2233, 3835, -5623, 6852}, {62, 64, 60, 54, 49, 23, 30}},
    {847.19, 131, 66, {203, 633, 1688,  2219, 3931,  6852},       {63, 66, 61, 54, 47, 28}},
    {849.12, 131, 66, {188, 650, 1680,  3890, 6859,  7656},       {62, 66, 61, 47, 27, 17}},
    {852.00, 130, 67, {180, 663, 1664,  3868, 6875},              {62, 66, 61, 48, 23}},
    {2838.19,122, 45, {116, -412, 1649, 2500, -3718, 4406},       {26, 24, 32, 31, 35, 40}},
};

/* Header shared by every layer of this utterance (§V2.1). Per-layer keys are
   added on top. Note there is no waveform layer: the PCM is referenced. */
std::vector<std::pair<std::string, std::string>> common_header() {
    return {
        {"xkl.format.version",     "2"},
        {"xkl.source.uri",         "file:///corpus/xkl-caldo-ghiaccio.wav"},
        {"xkl.source.capture_rate","16000"},
        {"xkl.pcm.uri",            "s3://your-bucket/pcm/caldo-ghiaccio.16k.f32"},
        {"xkl.pcm.sha256",         "0000000000000000000000000000000000000000000000000000000000000000"},
        {"xkl.pcm.sample_rate",    std::to_string(SAMPLE_RATE)},
        {"xkl.pcm.encoding",       "pcm_f32le"},
        {"xkl.pcm.duration_samples", "91000"},
        {"xkl.resampler",          "none/native-rate"},
        {"xkl.corpus.name",        "officina-demo"},
        {"xkl.corpus.id",          "018f3a2b-0000-7000-8000-000000000001"},
        {"xkl.recording.language", "it-IT"},
        {"xkl.transcription",      "caldo ghiaccio"},
        {"xkl.licence",            "CC-BY-4.0"},
        {"xkl.consent",            "research use; derived data redistributable"},
    };
}

std::shared_ptr<arrow::KeyValueMetadata> make_metadata(
    std::vector<std::pair<std::string, std::string>> extra) {
    auto kv = common_header();
    kv.insert(kv.end(), extra.begin(), extra.end());
    std::vector<std::string> keys, values;
    for (auto& [k, v] : kv) { keys.push_back(k); values.push_back(v); }
    return arrow::key_value_metadata(keys, values);
}

arrow::Status WriteStream(const std::string& path,
                          const std::shared_ptr<arrow::Schema>& schema,
                          const std::shared_ptr<arrow::RecordBatch>& batch) {
    ARROW_ASSIGN_OR_RAISE(auto out, arrow::io::FileOutputStream::Open(path));
    ARROW_ASSIGN_OR_RAISE(auto writer, arrow::ipc::MakeStreamWriter(out, schema));
    ARROW_RETURN_NOT_OK(writer->WriteRecordBatch(*batch));
    ARROW_RETURN_NOT_OK(writer->Close());
    return out->Close();
}

/* ---- formants: t0, n_peaks, freq_hz[8], amp_db[8] ----------------------- */
arrow::Status WriteFormants(const std::string& dir) {
    auto pool = arrow::default_memory_pool();

    arrow::Int64Builder t0_b(pool);
    arrow::Int32Builder n_b(pool);
    auto freq_values = std::make_shared<arrow::Int32Builder>(pool);
    auto amp_values  = std::make_shared<arrow::Int32Builder>(pool);
    arrow::FixedSizeListBuilder freq_b(pool, freq_values, MAX_PEAKS);
    arrow::FixedSizeListBuilder amp_b(pool, amp_values, MAX_PEAKS);

    for (const auto& r : kReadings) {
        ARROW_RETURN_NOT_OK(t0_b.Append(ms_to_samples(r.t_ms)));
        ARROW_RETURN_NOT_OK(n_b.Append(static_cast<int32_t>(r.freq.size())));
        ARROW_RETURN_NOT_OK(freq_b.Append());
        ARROW_RETURN_NOT_OK(amp_b.Append());
        for (int i = 0; i < MAX_PEAKS; ++i) {
            const bool present = i < static_cast<int>(r.freq.size());
            /* 0 is the padding sentinel: not a possible formant frequency, and
               distinct from a negative (hidden) one. n_peaks is authoritative. */
            ARROW_RETURN_NOT_OK(freq_values->Append(present ? r.freq[i] : 0));
            ARROW_RETURN_NOT_OK(amp_values->Append(present ? r.amp[i]  : 0));
        }
    }

    std::shared_ptr<arrow::Array> t0, n, freq, amp;
    ARROW_RETURN_NOT_OK(t0_b.Finish(&t0));
    ARROW_RETURN_NOT_OK(n_b.Finish(&n));
    ARROW_RETURN_NOT_OK(freq_b.Finish(&freq));
    ARROW_RETURN_NOT_OK(amp_b.Finish(&amp));

    auto schema = arrow::schema(
        {arrow::field("t0", arrow::int64()),
         arrow::field("n_peaks", arrow::int32()),
         arrow::field("freq_hz", arrow::fixed_size_list(arrow::int32(), MAX_PEAKS)),
         arrow::field("amp_db",  arrow::fixed_size_list(arrow::int32(), MAX_PEAKS))},
        make_metadata({
            {"layers.formants", "formants.lpc.klatt_v1"},
            {"types.formants.lpc.klatt_v1", "/parameters/formants.klatt.yaml"},
            {"xkl.layer.units.freq_hz", "Hz"},
            {"xkl.layer.units.amp_db",  "dB"},
            {"xkl.layer.note",
             "freq_hz < 0 marks a hidden formant; magnitude is the estimate. "
             "Slots beyond n_peaks are 0-padded."},
        }));

    auto batch = arrow::RecordBatch::Make(schema, kReadings.size(), {t0, n, freq, amp});
    return WriteStream(dir + "/formants.lpc.klatt_v1.arrow", schema, batch);
}

/* ---- pitch: t0, f0_hz, rms_db (plain scalars) --------------------------- */
arrow::Status WritePitch(const std::string& dir) {
    auto pool = arrow::default_memory_pool();
    arrow::Int64Builder t0_b(pool);
    arrow::Int32Builder f0_b(pool), rms_b(pool);

    for (const auto& r : kReadings) {
        ARROW_RETURN_NOT_OK(t0_b.Append(ms_to_samples(r.t_ms)));
        ARROW_RETURN_NOT_OK(f0_b.Append(r.f0_hz));
        ARROW_RETURN_NOT_OK(rms_b.Append(r.rms_db));
    }

    std::shared_ptr<arrow::Array> t0, f0, rms;
    ARROW_RETURN_NOT_OK(t0_b.Finish(&t0));
    ARROW_RETURN_NOT_OK(f0_b.Finish(&f0));
    ARROW_RETURN_NOT_OK(rms_b.Finish(&rms));

    auto schema = arrow::schema(
        {arrow::field("t0", arrow::int64()),
         arrow::field("f0_hz", arrow::int32()),
         arrow::field("rms_db", arrow::int32())},
        make_metadata({
            {"layers.pitch", "pitch.acf.v1"},
            {"types.pitch.acf.v1", "/parameters/pitch.acf.yaml"},
            {"xkl.layer.note", "f0_hz = 0 means no pitch detected (unvoiced)."},
        }));

    auto batch = arrow::RecordBatch::Make(schema, kReadings.size(), {t0, f0, rms});
    return WriteStream(dir + "/pitch.acf.v1.arrow", schema, batch);
}

/* ---- annotation.words: t0, text (variable length) ----------------------- */
arrow::Status WriteWords(const std::string& dir) {
    auto pool = arrow::default_memory_pool();
    arrow::Int64Builder t0_b(pool);
    arrow::StringBuilder text_b(pool);

    /* Interval tiers tile gaplessly, so silence is an explicit empty label and
       each interval ends where the next begins (§V2.3). The tier's end is in
       the header, which is what gives the final interval an end. */
    const std::vector<std::pair<double, std::string>> words = {
        {   0.0, ""},
        { 500.0, "caldo"},
        { 900.0, ""},
        {2700.0, "ghiaccio"},
        {3400.0, ""},
    };

    for (const auto& [ms, w] : words) {
        ARROW_RETURN_NOT_OK(t0_b.Append(ms_to_samples(ms)));
        ARROW_RETURN_NOT_OK(text_b.Append(w));
    }

    std::shared_ptr<arrow::Array> t0, text;
    ARROW_RETURN_NOT_OK(t0_b.Finish(&t0));
    ARROW_RETURN_NOT_OK(text_b.Finish(&text));

    auto schema = arrow::schema(
        {arrow::field("t0", arrow::int64()),
         arrow::field("text", arrow::utf8())},
        make_metadata({
            {"layers.words", "annotation.words.v1"},
            {"types.annotation.words.v1", "/parameters/annotation.words.yaml"},
            {"xkl.tier.kind", "interval"},
            {"xkl.tier.extent_samples", "91000"},
            {"xkl.layer.note",
             "Gapless interval tier: each interval ends where the next begins; "
             "the last ends at xkl.tier.extent_samples. Empty text = silence."},
        }));

    auto batch = arrow::RecordBatch::Make(schema, words.size(), {t0, text});
    return WriteStream(dir + "/annotation.words.v1.arrow", schema, batch);
}

}  // namespace

int main(int argc, char** argv) {
    const std::string dir = (argc > 1) ? argv[1] : "/tmp/xkl-example";

    for (auto fn : {&WriteFormants, &WritePitch, &WriteWords}) {
        if (auto st = fn(dir); !st.ok()) {
            std::cerr << "write failed: " << st.ToString() << "\n"
                      << "(does the directory " << dir << " exist?)\n";
            return 1;
        }
    }

    std::cout << "wrote three layer streams to " << dir << "/\n"
              << "  formants.lpc.klatt_v1.arrow    " << kReadings.size() << " frames\n"
              << "  pitch.acf.v1.arrow             " << kReadings.size() << " frames\n"
              << "  annotation.words.v1.arrow      5 intervals\n\n"
              << "read them back with:\n"
              << "  python3 examples/read_layers.py " << dir << "\n";
    return 0;
}
