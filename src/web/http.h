#pragma once

#include <cstdint>
#include <string>

namespace http
{
class Server
{
  public:
	Server(const std::string& host, std::uint16_t port);

	void run();
};
}	 // namespace http
