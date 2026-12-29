#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <string>
#include <thread>

// A minimal blocking HTTP/1.1 server on POSIX sockets.
namespace http
{
struct Request
{
	std::string method;
	std::string path;
	std::string body;
};

struct Response
{
	int status = 200;
	std::string content_type = "text/plain";
	std::string body;
};

enum class ReadError
{
	disconnected,
	malformed,
	too_large
};

// Owns a file descriptor and closes it.
class Socket
{
public:
	explicit Socket(int fd) : fd_(fd) {}
	Socket(const Socket &) = delete;
	Socket &operator=(const Socket &) = delete;
	~Socket();

	int fd() const { return fd_; }
	bool valid() const { return fd_ >= 0; }

private:
	int fd_;
};

class Server
{
public:
	Server(const std::string &host, std::uint16_t port);

	// Serve static files and API requests concurrently. The handler owns its synchronization.
	template< class Handler >
	[[noreturn]] void run(Handler &&handler)
	{
		std::array< std::jthread, 5 > workers;
		for (auto &worker : workers)
			worker = std::jthread([&] { serve(handler); });
		serve(handler);
	}

private:
	template< class Handler >
	[[noreturn]] void serve(Handler &handler) const
	{
		while (true)
		{
			const Socket client = accept_client();
			if (!client.valid())
				continue;
			if (const auto request = read_request(client))
				send_response(client, handler(*request));
			else if (request.error() == ReadError::too_large)
				send_response(client, { .status = 413, .body = "Too large" });
			else if (request.error() == ReadError::malformed)
				send_response(client, { .status = 400, .body = "Bad request" });
		}
	}

	Socket accept_client() const;
	static std::expected< Request, ReadError > read_request(const Socket &client);
	static void send_response(const Socket &client, const Response &response);

	Socket listener_;
};
}	 // namespace http
