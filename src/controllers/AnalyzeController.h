#pragma once
//
// POST /analyze and GET /capabilities - section 4.7.
//
// These supersede GET/PUT /v1/waveforms/{id}/state, which were the walking
// skeleton that proved the S3 path. Section 4.7 is explicit that those are to
// be removed rather than extended once this lands.
//
// M2 scope: source.uri over file://, optional resample_to, one or more
// analyses resolved through the registry, and both Accept modes. Deferred -
// `range` (M3, needs the planner and context_samples), `output.uri` (M5,
// needs presigned URLs), dependency expansion and caching (M3).
//
#include <drogon/HttpController.h>

#include "registry.h"

class AnalyzeController : public drogon::HttpController<AnalyzeController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(AnalyzeController::analyze, "/analyze", drogon::Post);
    ADD_METHOD_TO(AnalyzeController::capabilities, "/capabilities", drogon::Get);
    METHOD_LIST_END

    AnalyzeController();

    void analyze(const drogon::HttpRequestPtr &req,
                 std::function<void(const drogon::HttpResponsePtr &)> &&callback);

    void capabilities(const drogon::HttpRequestPtr &req,
                      std::function<void(const drogon::HttpResponsePtr &)> &&callback);

private:
    xkl::analysis::Registry registry_;
};
