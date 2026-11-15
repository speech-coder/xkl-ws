#include "arrow_sink.h"

#include <arrow/api.h>
#include <arrow/io/api.h>
#include <arrow/ipc/api.h>

#include <vector>

namespace xkl::analysis {

struct ArrowLayerSink::Impl {
    std::string dir;
    SourceInfo  source;
    LayerSpec   spec;
    std::string error;
    std::int64_t frames = 0;

    arrow::Int64Builder t0;
    std::vector<std::shared_ptr<arrow::Int32Builder>> value_cols;

    void Fail(const arrow::Status& s, const std::string& what) {
        if (error.empty()) error = what + ": " + s.ToString();
    }
};

ArrowLayerSink::ArrowLayerSink(std::string dir, SourceInfo source)
    : impl_(new Impl) {
    impl_->dir = std::move(dir);
    impl_->source = std::move(source);
}

ArrowLayerSink::~ArrowLayerSink() = default;

const std::string& ArrowLayerSink::error() const { return impl_->error; }
std::int64_t ArrowLayerSink::frames_written() const { return impl_->frames; }

void ArrowLayerSink::BeginLayer(const LayerSpec& spec) {
    impl_->spec = spec;
    impl_->frames = 0;
    impl_->t0.Reset();
    impl_->value_cols.clear();
    for (int d = 0; d < spec.dim; ++d)
        impl_->value_cols.push_back(std::make_shared<arrow::Int32Builder>());
}

void ArrowLayerSink::EmitFrame(std::int64_t t0_samples,
                               const std::int32_t* values, int dim) {
    if (!impl_->error.empty()) return;
    if (dim != impl_->spec.dim) {
        impl_->error = "frame dim " + std::to_string(dim) +
                       " does not match layer dim " +
                       std::to_string(impl_->spec.dim);
        return;
    }
    arrow::Status s = impl_->t0.Append(t0_samples);
    if (!s.ok()) { impl_->Fail(s, "append t0"); return; }
    for (int d = 0; d < dim; ++d) {
        s = impl_->value_cols[d]->Append(values[d]);
        if (!s.ok()) { impl_->Fail(s, "append value"); return; }
    }
    ++impl_->frames;
}

void ArrowLayerSink::EmitFrame(std::int64_t t0_samples,
                               const float* values, int dim) {
    // The file sink is the CLI probes' path and carries int32 layers only.
    // Rejecting is better than converting: a float32 layer silently written as
    // int32 would lose exactly the precision section 1.5 says such layers
    // exist to keep.
    (void)t0_samples; (void)values; (void)dim;
    if (impl_->error.empty())
        impl_->error = "this sink writes int32 layers; " +
                       impl_->spec.layer_id + " declares float32";
}

void ArrowLayerSink::EndLayer() {
    if (!impl_->error.empty()) return;

    std::vector<std::shared_ptr<arrow::Field>>  fields;
    std::vector<std::shared_ptr<arrow::Array>>  arrays;

    // t0 first: it is the one column every layer has, and the one a consumer
    // range-scans on.
    std::shared_ptr<arrow::Array> t0_arr;
    arrow::Status s = impl_->t0.Finish(&t0_arr);
    if (!s.ok()) { impl_->Fail(s, "finish t0"); return; }
    fields.push_back(arrow::field("t0", arrow::int64(), /*nullable=*/false));
    arrays.push_back(t0_arr);

    for (int d = 0; d < impl_->spec.dim; ++d) {
        std::shared_ptr<arrow::Array> a;
        s = impl_->value_cols[d]->Finish(&a);
        if (!s.ok()) { impl_->Fail(s, "finish value"); return; }
        const std::string name =
            impl_->spec.dim == 1 ? "value" : "value_" + std::to_string(d);
        fields.push_back(arrow::field(name, arrow::int32(), false));
        arrays.push_back(a);
    }

    // Schema metadata, names exactly as xkl-arrow-schema.md V2.1 defines them.
    const SourceInfo& src = impl_->source;
    auto md = arrow::key_value_metadata(
        {"xkl.format.version",
         "xkl.source.uri", "xkl.source.sha256", "xkl.source.capture_rate",
         "xkl.source.container",
         "xkl.pcm.sample_rate", "xkl.pcm.encoding", "xkl.pcm.duration_samples",
         "xkl.pcm.sha256", "xkl.resampler",
         "xkl.layer.id", "xkl.layer.type", "xkl.layer.dim",
         "xkl.layer.dtype",
         "xkl.layer.hop_samples", "xkl.layer.window_samples"},
        {"2",
         src.source_uri, src.source_sha256,
         std::to_string(src.capture_rate_hz), src.container,
         std::to_string(src.pcm_sample_rate), src.pcm_encoding,
         std::to_string(src.pcm_duration_samples), src.pcm_sha256,
         src.resampler,
         impl_->spec.layer_id, impl_->spec.type,
         std::to_string(impl_->spec.dim),
         impl_->spec.value_type == ValueType::Float32 ? "float32" : "int32",
         std::to_string(impl_->spec.hop_samples),
         std::to_string(impl_->spec.window_samples)});

    auto schema = arrow::schema(fields, md);
    auto batch  = arrow::RecordBatch::Make(schema, impl_->frames, arrays);

    const std::string path = impl_->dir + "/" + impl_->spec.layer_id + ".arrow";
    auto outr = arrow::io::FileOutputStream::Open(path);
    if (!outr.ok()) { impl_->Fail(outr.status(), "open " + path); return; }
    auto out = *outr;

    auto wr = arrow::ipc::MakeStreamWriter(out, schema);
    if (!wr.ok()) { impl_->Fail(wr.status(), "make writer"); return; }
    auto writer = *wr;

    s = writer->WriteRecordBatch(*batch);
    if (!s.ok()) { impl_->Fail(s, "write batch"); return; }
    s = writer->Close();
    if (!s.ok()) { impl_->Fail(s, "close writer"); return; }
    s = out->Close();
    if (!s.ok()) { impl_->Fail(s, "close file"); return; }
}

}  // namespace xkl::analysis

// ---------------------------------------------------------------------------
// ArrowBufferSink
// ---------------------------------------------------------------------------

namespace xkl::analysis {

struct ArrowBufferSink::Impl {
    SourceInfo  source;
    LayerSpec   spec;
    std::string error;
    std::string ipc;
    std::vector<std::int64_t> t0;
    std::vector<std::int32_t> values;
    std::vector<float>        fvalues;
};

ArrowBufferSink::ArrowBufferSink(SourceInfo source) : impl_(new Impl) {
    impl_->source = std::move(source);
}
ArrowBufferSink::~ArrowBufferSink() = default;

const std::string& ArrowBufferSink::error() const { return impl_->error; }
std::int64_t ArrowBufferSink::frames_written() const {
    return static_cast<std::int64_t>(impl_->t0.size());
}
const LayerSpec& ArrowBufferSink::spec() const { return impl_->spec; }
const std::string& ArrowBufferSink::ipc() const { return impl_->ipc; }
const std::vector<std::int64_t>& ArrowBufferSink::t0() const { return impl_->t0; }
const std::vector<std::int32_t>& ArrowBufferSink::values() const {
    return impl_->values;
}

void ArrowBufferSink::BeginLayer(const LayerSpec& spec) {
    impl_->spec = spec;
    impl_->t0.clear();
    impl_->values.clear();
    impl_->ipc.clear();
}

void ArrowBufferSink::EmitFrame(std::int64_t t0_samples,
                                const std::int32_t* values, int dim) {
    if (!impl_->error.empty()) return;
    if (impl_->spec.value_type != ValueType::Int32) {
        impl_->error = "layer declares float32 but int32 frames were emitted";
        return;
    }
    if (dim != impl_->spec.dim) {
        impl_->error = "frame dim does not match layer dim";
        return;
    }
    impl_->t0.push_back(t0_samples);
    for (int d = 0; d < dim; ++d) impl_->values.push_back(values[d]);
}

void ArrowBufferSink::EmitFrame(std::int64_t t0_samples,
                                const float* values, int dim) {
    if (!impl_->error.empty()) return;
    if (impl_->spec.value_type != ValueType::Float32) {
        impl_->error = "layer declares int32 but float32 frames were emitted";
        return;
    }
    if (dim != impl_->spec.dim) {
        impl_->error = "frame dim does not match layer dim";
        return;
    }
    impl_->t0.push_back(t0_samples);
    for (int d = 0; d < dim; ++d) impl_->fvalues.push_back(values[d]);
}

void ArrowBufferSink::EndLayer() {
    if (!impl_->error.empty()) return;

    const bool is_float = impl_->spec.value_type == ValueType::Float32;
    const int  dim = impl_->spec.dim;

    arrow::Int64Builder t0b;
    arrow::Status s = t0b.AppendValues(impl_->t0);
    if (!s.ok()) { impl_->error = "append t0: " + s.ToString(); return; }
    std::shared_ptr<arrow::Array> t0a, va;
    s = t0b.Finish(&t0a);
    if (!s.ok()) { impl_->error = "finish t0: " + s.ToString(); return; }

    // dim > 1 becomes a fixed_size_list so a consumer gets a real matrix back
    // rather than a flat column it has to reshape (V2.2).
    if (is_float) {
        auto child = std::make_shared<arrow::FloatBuilder>();
        arrow::FixedSizeListBuilder flb(arrow::default_memory_pool(), child, dim);
        arrow::FloatBuilder plain;
        if (dim == 1) {
            s = plain.AppendValues(impl_->fvalues);
            if (s.ok()) s = plain.Finish(&va);
        } else {
            for (std::size_t i = 0; i < impl_->fvalues.size(); i += dim) {
                s = flb.Append();
                if (!s.ok()) break;
                s = child->AppendValues(&impl_->fvalues[i], dim);
                if (!s.ok()) break;
            }
            if (s.ok()) s = flb.Finish(&va);
        }
    } else {
        auto child = std::make_shared<arrow::Int32Builder>();
        arrow::FixedSizeListBuilder flb(arrow::default_memory_pool(), child, dim);
        arrow::Int32Builder plain;
        if (dim == 1) {
            s = plain.AppendValues(impl_->values);
            if (s.ok()) s = plain.Finish(&va);
        } else {
            for (std::size_t i = 0; i < impl_->values.size(); i += dim) {
                s = flb.Append();
                if (!s.ok()) break;
                s = child->AppendValues(&impl_->values[i], dim);
                if (!s.ok()) break;
            }
            if (s.ok()) s = flb.Finish(&va);
        }
    }
    if (!s.ok()) { impl_->error = "finish values: " + s.ToString(); return; }

    const SourceInfo& src = impl_->source;
    auto md = arrow::key_value_metadata(
        {"xkl.format.version",
         "xkl.source.uri", "xkl.source.sha256", "xkl.source.capture_rate",
         "xkl.source.container",
         "xkl.pcm.sample_rate", "xkl.pcm.encoding", "xkl.pcm.duration_samples",
         "xkl.pcm.sha256", "xkl.resampler",
         "xkl.layer.id", "xkl.layer.type", "xkl.layer.dim",
         "xkl.layer.dtype",
         "xkl.layer.hop_samples", "xkl.layer.window_samples"},
        {"2",
         src.source_uri, src.source_sha256,
         std::to_string(src.capture_rate_hz), src.container,
         std::to_string(src.pcm_sample_rate), src.pcm_encoding,
         std::to_string(src.pcm_duration_samples), src.pcm_sha256,
         src.resampler,
         impl_->spec.layer_id, impl_->spec.type,
         std::to_string(impl_->spec.dim),
         impl_->spec.value_type == ValueType::Float32 ? "float32" : "int32",
         std::to_string(impl_->spec.hop_samples),
         std::to_string(impl_->spec.window_samples)});

    auto schema = arrow::schema(
        {arrow::field("t0", arrow::int64(), false),
         arrow::field("value", va->type(), false)}, md);
    auto batch = arrow::RecordBatch::Make(
        schema, static_cast<std::int64_t>(impl_->t0.size()), {t0a, va});

    auto outr = arrow::io::BufferOutputStream::Create();
    if (!outr.ok()) { impl_->error = "buffer: " + outr.status().ToString(); return; }
    auto out = *outr;

    auto wr = arrow::ipc::MakeStreamWriter(out, schema);
    if (!wr.ok()) { impl_->error = "writer: " + wr.status().ToString(); return; }
    auto writer = *wr;

    s = writer->WriteRecordBatch(*batch);
    if (!s.ok()) { impl_->error = "write: " + s.ToString(); return; }
    s = writer->Close();
    if (!s.ok()) { impl_->error = "close writer: " + s.ToString(); return; }

    auto bufr = out->Finish();
    if (!bufr.ok()) { impl_->error = "finish: " + bufr.status().ToString(); return; }
    impl_->ipc.assign(reinterpret_cast<const char*>((*bufr)->data()),
                      static_cast<std::size_t>((*bufr)->size()));
}

}  // namespace xkl::analysis
