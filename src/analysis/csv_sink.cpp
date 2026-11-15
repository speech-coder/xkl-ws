#include "csv_sink.h"

namespace xkl::analysis {

CsvLayerSink::CsvLayerSink(std::string dir) : dir_(std::move(dir)) {}

CsvLayerSink::~CsvLayerSink() { if (fp_ != nullptr) std::fclose(fp_); }

void CsvLayerSink::BeginLayer(const LayerSpec& spec) {
    const std::string path = dir_ + "/" + spec.layer_id + ".csv";
    fp_ = std::fopen(path.c_str(), "w");
    if (fp_ == nullptr) { error_ = "cannot write " + path; return; }
    dim_ = spec.dim;
    std::fprintf(fp_, "t0");
    for (int d = 0; d < spec.dim; ++d) {
        if (spec.dim == 1) std::fprintf(fp_, ",value");
        else               std::fprintf(fp_, ",value_%d", d);
    }
    std::fprintf(fp_, "\n");
}

void CsvLayerSink::EmitFrame(std::int64_t t0_samples,
                             const std::int32_t* values, int dim) {
    if (fp_ == nullptr || !error_.empty()) return;
    if (dim != dim_) { error_ = "frame dim does not match layer dim"; return; }
    std::fprintf(fp_, "%lld", static_cast<long long>(t0_samples));
    for (int d = 0; d < dim; ++d) std::fprintf(fp_, ",%d", values[d]);
    std::fprintf(fp_, "\n");
}

void CsvLayerSink::EmitFrame(std::int64_t t0_samples,
                             const float* values, int dim) {
    if (fp_ == nullptr || !error_.empty()) return;
    if (dim != dim_) { error_ = "frame dim does not match layer dim"; return; }
    std::fprintf(fp_, "%lld", static_cast<long long>(t0_samples));
    // %.9g round-trips float exactly, so the CSV and the Arrow carry the same
    // numbers and can still be compared value by value.
    for (int d = 0; d < dim; ++d) std::fprintf(fp_, ",%.9g", values[d]);
    std::fprintf(fp_, "\n");
}

void CsvLayerSink::EndLayer() {
    if (fp_ != nullptr) { std::fclose(fp_); fp_ = nullptr; }
}

}  // namespace xkl::analysis
