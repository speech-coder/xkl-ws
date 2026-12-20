#include "WaveformStateController.h"
#include "../docvalidate/DocCheck.h"
#include "../s3/S3Env.h"

#include <drogon/drogon.h>
#include <json/json.h>

using namespace drogon;

namespace
{
Json::Value errorJson(const std::string &message)
{
    Json::Value j;
    j["error"] = message;
    return j;
}
}  // namespace

WaveformStateController::WaveformStateController()
{
    const Json::Value &custom = drogon::app().getCustomConfig();
    const Json::Value &s3cfg = custom["s3"];

    S3Client::Config cfg;
    cfg.endpoint = s3cfg.get("endpoint", "").asString();
    cfg.region = s3cfg.get("region", "us-east-1").asString();
    cfg.accessKey = s3cfg.get("access_key", "").asString();
    cfg.secretKey = s3cfg.get("secret_key", "").asString();
    cfg.bucket = s3cfg.get("bucket", "").asString();

    s3_ = std::make_unique<S3Client>(s3ConfigFromEnvironment(std::move(cfg)));
}

std::string WaveformStateController::stateKey(const std::string &id)
{
    return "waveforms/" + id + "/state.yaml";
}

void WaveformStateController::getState(const HttpRequestPtr &req,
                                        std::function<void(const HttpResponsePtr &)> &&callback,
                                        std::string id)
{
    (void)req;
    auto result = s3_->getObject(stateKey(id));
    if (!result.found)
    {
        // 404 only when S3 itself said so; a timeout or an unreachable server
        // is not "no such state".
        const int status = S3Client::clientStatusForGet(result);
        const bool missing = (status == 404);
        auto resp = HttpResponse::newHttpJsonResponse(
            errorJson(missing ? "waveform state not found: " + id
                              : "failed to read waveform state: " + result.error));
        resp->setStatusCode(status == 404 ? k404NotFound : status == 504 ? k504GatewayTimeout : k502BadGateway);
        callback(resp);
        return;
    }

    auto resp = HttpResponse::newHttpResponse();
    resp->setStatusCode(k200OK);
    resp->setContentTypeString(result.contentType.empty() ? "application/yaml" : result.contentType);
    resp->setBody(result.body);
    callback(resp);
}

void WaveformStateController::putState(const HttpRequestPtr &req,
                                        std::function<void(const HttpResponsePtr &)> &&callback,
                                        std::string id)
{
    const std::string body(req->body());

    auto check = DocCheck::check(body);
    if (!check.ok)
    {
        auto resp = HttpResponse::newHttpJsonResponse(errorJson(check.error));
        resp->setStatusCode(k400BadRequest);
        callback(resp);
        return;
    }

    std::string contentType(req->getHeader("Content-Type"));
    if (contentType.empty())
    {
        contentType = "application/yaml";
    }

    const std::string key = stateKey(id);
    auto put = s3_->putObject(key, body, contentType);
    if (!put.ok)
    {
        auto resp = HttpResponse::newHttpJsonResponse(errorJson("failed to store waveform state: " + put.error));
        resp->setStatusCode(k502BadGateway);
        callback(resp);
        return;
    }

    Json::Value j;
    j["key"] = key;
    auto resp = HttpResponse::newHttpJsonResponse(j);
    resp->setStatusCode(k201Created);
    callback(resp);
}
