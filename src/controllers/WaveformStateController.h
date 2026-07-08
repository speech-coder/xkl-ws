#pragma once
#include <drogon/HttpController.h>
#include <memory>

#include "../s3/S3Client.h"

class WaveformStateController : public drogon::HttpController<WaveformStateController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(WaveformStateController::getState, "/v1/waveforms/{1}/state", drogon::Get);
    ADD_METHOD_TO(WaveformStateController::putState, "/v1/waveforms/{1}/state", drogon::Put);
    METHOD_LIST_END

    WaveformStateController();

    void getState(const drogon::HttpRequestPtr &req,
                  std::function<void(const drogon::HttpResponsePtr &)> &&callback,
                  std::string id);

    void putState(const drogon::HttpRequestPtr &req,
                  std::function<void(const drogon::HttpResponsePtr &)> &&callback,
                  std::string id);

private:
    std::unique_ptr<S3Client> s3_;

    static std::string stateKey(const std::string &id);
};
