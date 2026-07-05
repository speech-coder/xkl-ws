#include <drogon/drogon.h>

int main()
{
    drogon::app().loadConfigFile("config/config.yaml");
    drogon::app().run();
    return 0;
}
