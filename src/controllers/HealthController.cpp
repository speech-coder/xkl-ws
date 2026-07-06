#include "HealthController.h"
#include <json/json.h>

using namespace drogon;

void HealthController::asyncHandleHttpRequest(const HttpRequestPtr &req,
                                               std::function<void(const HttpResponsePtr &)> &&callback)
{
    (void)req;
    Json::Value json;
    json["status"] = "ok";
    auto resp = HttpResponse::newHttpJsonResponse(json);
    callback(resp);
}
