#include <cstdint>
#include <format>
#include <iostream>
#include <ostream>
#include <string>

#include "simulation.h"
#include "web_app.h"
#include "http.h"

namespace
{
    struct Options
    {
        std::string host = "0.0.0.0";
        std::uint16_t port = 8181;
    };
}

int main()
{
    Options options;

    Simulation simulation;
    WebApp app(simulation);
    http::server server(options.host, options.port);

    std::cout << std::format(
        "Fluid Simulation: http://{}:{}\n",
        options.port,
        options.host
    ) << std::flush;

    server.run();
}