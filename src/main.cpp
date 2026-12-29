#include "http.h"
#include "simulation.h"
#include "web_app.h"

#include <cstdint>
#include <format>
#include <iostream>
#include <ostream>
#include <string>

namespace
{
struct Options
{
	std::string host = "0.0.0.0";
	std::uint16_t port = 8181;
};
} // namespace

int main()
{
	try
	{
		Options options;

		Simulation simulation;
		WebApp app(simulation);
		http::Server server(options.host, options.port);

		std::cout << std::format(
			"Fluid Simulation: http://{}:{}\n",
			options.port,
			options.host) << std::flush;

		server.run();
	} catch (const std::exception& e)
	{
		std::cerr << e.what() << '\n';
		return 1;
	}
}
