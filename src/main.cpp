#include "http.h"
#include "simulation.h"
#include "web_app.h"

#include <charconv>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace
{
struct Options
{
	std::string host = "0.0.0.0";
	std::uint16_t port = 8181;
	std::filesystem::path map = std::filesystem::path(PROJECT_ROOT) / "base.txt";
};

Options parse_options(int argc, char* argv[])
{
	Options options;
	for (int i = 1; i < argc; ++i)
	{
		const std::string_view flag = argv[i];
		if (flag != "--host" && flag != "--port" && flag != "--map")
			throw std::runtime_error("Unknown option: " + std::string(flag));
		if (++i == argc)
			throw std::runtime_error("Missing value for " + std::string(flag));
		const std::string_view value = argv[i];
		if (flag == "--host")
			options.host = value;
		else if (flag == "--map")
			options.map = std::filesystem::path(PROJECT_ROOT) / value;
		else
		{
			const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), options.port);
			if (error != std::errc{} || end != value.data() + value.size() || options.port == 0)
				throw std::runtime_error("Port must be between 1 and 65535");
		}
	}
	return options;
}
} // namespace

int main(int argc, char* argv[])
{
	if (argc == 2 && std::string_view(argv[1]) == "--help")
	{
		std::cout << "Usage: fluid_simulation [--host IPv4] [--port 8181] [--map base.txt]\n";
		return 0;
	}

	try
	{
		auto [host, port, map] = parse_options(argc, argv);

		Simulation simulation(map);
		http::Server server(host, port);
		WebApp app(simulation, std::filesystem::path(PROJECT_ROOT) / "web");

		std::cout << std::format(
			"ASCII Fluid Simulation: http://{}:{} (listening on {})\n",
			host == "0.0.0.0" ? "127.0.0.1" : host,
			port,
			host) << std::flush;
		server.run(app);
	} catch (const std::exception& error)
	{
		std::cerr << "Error occurred: " << error.what() << '\n';
		return 1;
	}
}
