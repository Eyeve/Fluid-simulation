#include "http.h"

#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <charconv>
#include <chrono>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace
{
constexpr std::size_t max_headers = 8192;
constexpr std::size_t max_body = 512;
using Clock = std::chrono::steady_clock;

[[noreturn]] void socket_error(const char* operation)
{
	throw std::system_error(errno, std::generic_category(), operation);
}

int open_listener(const std::string& host, std::uint16_t port)
{
	sockaddr_in address{};
	address.sin_family = AF_INET;
	address.sin_port = htons(port);
	if (inet_pton(AF_INET, host.c_str(), &address.sin_addr) != 1)
		throw std::runtime_error("Host must be an IPv4 address");

	const int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		socket_error("socket");
	const int reuse = 1;
	const auto fail = [fd](const char* operation) {
		const auto error = std::system_error(errno, std::generic_category(), operation);
		close(fd);
		throw error;
	};
	if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) != 0)
		fail("setsockopt");
	if (bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
		fail("bind");
	if (listen(fd, 64) != 0)
		fail("listen");
	return fd;
}

bool receive(int fd, Clock::time_point deadline, std::string& data)
{
	while (Clock::now() < deadline)
	{
		const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
		pollfd event{fd, POLLIN, 0};
		const int ready = poll(&event, 1, static_cast<int>(remaining.count()));
		if (ready < 0 && errno == EINTR)
			continue;
		if (ready <= 0)
			return false;
		char buffer[2048];
		const auto count = recv(fd, buffer, sizeof(buffer), 0);
		if (count < 0 && errno == EINTR)
			continue;
		if (count <= 0)
			return false;
		data.append(buffer, static_cast<std::size_t>(count));
		return true;
	}
	return false;
}

bool send_all(int fd, std::string_view data)
{
	while (!data.empty())
	{
		const auto sent = send(fd, data.data(), data.size(), MSG_NOSIGNAL);
		if (sent < 0 && errno == EINTR)
			continue;
		if (sent <= 0)
			return false;
		data.remove_prefix(static_cast<std::size_t>(sent));
	}
	return true;
}

std::string_view reason(int status)
{
	switch (status)
	{
		case 200: return "OK";
		case 400: return "Bad Request";
		case 404: return "Not Found";
		case 413: return "Content Too Large";
		case 503: return "Service Unavailable";
		default: return "Internal Server Error";
	}
}

std::string_view trim(std::string_view text)
{
	const auto start = text.find_first_not_of(" \t");
	if (start == text.npos)
		return {};
	return text.substr(start, text.find_last_not_of(" \t") - start + 1);
}
} // namespace

namespace http
{
Socket::~Socket()
{
	if (valid())
		close(fd_);
}

Server::Server(const std::string& host, std::uint16_t port) : listener_(open_listener(host, port)) {}

Socket Server::accept_client() const
{
	const int fd = accept(listener_.fd(), nullptr, nullptr);
	if (fd >= 0)
	{
		const timeval timeout{3, 0};
		setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
	}
	else if (errno != EINTR)
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
	return Socket(fd);
}

std::expected<Request, ReadError> Server::read_request(const Socket& client)
{
	const auto deadline = Clock::now() + std::chrono::seconds(3);
	std::string data;
	std::size_t headers_end;
	while ((headers_end = data.find("\r\n\r\n")) == data.npos)
	{
		if (data.size() >= max_headers)
			return std::unexpected(ReadError::too_large);
		if (!receive(client.fd(), deadline, data))
			return std::unexpected(ReadError::disconnected);
	}
	const auto body_start = headers_end + 4;
	if (body_start > max_headers)
		return std::unexpected(ReadError::too_large);

	Request request;
	std::size_t body_size = 0;
	{
		std::string_view headers(data.data(), headers_end);
		const auto first_end = headers.find("\r\n");
		const auto first = headers.substr(0, first_end);
		const auto method_end = first.find(' ');
		if (method_end == first.npos)
			return std::unexpected(ReadError::malformed);
		const auto path_end = first.find(' ', method_end + 1);
		if (path_end == first.npos || (first.substr(path_end + 1) != "HTTP/1.1" &&
		                               first.substr(path_end + 1) != "HTTP/1.0"))
			return std::unexpected(ReadError::malformed);
		request.method = first.substr(0, method_end);
		request.path = first.substr(method_end + 1, path_end - method_end - 1);
		if (request.method.empty() || !request.path.starts_with('/'))
			return std::unexpected(ReadError::malformed);

		bool has_length = false;
		while (headers.find("\r\n") != headers.npos)
		{
			headers.remove_prefix(headers.find("\r\n") + 2);
			const auto line = headers.substr(0, headers.find("\r\n"));
			const auto colon = line.find(':');
			if (colon == line.npos || colon == 0)
				return std::unexpected(ReadError::malformed);
			std::string name(line.substr(0, colon));
			for (char& c : name)
			{
				if (c >= 'A' && c <= 'Z')
					c += 'a' - 'A';
				if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '-')
					return std::unexpected(ReadError::malformed);
			}
			if (name == "transfer-encoding") // This server accepts only fixed-length bodies.
				return std::unexpected(ReadError::malformed);
			if (name != "content-length")
				continue;
			const auto value = trim(line.substr(colon + 1));
			if (has_length || value.empty())
				return std::unexpected(ReadError::malformed);
			const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), body_size);
			if (error == std::errc::result_out_of_range || body_size > max_body)
				return std::unexpected(ReadError::too_large);
			if (error != std::errc{} || end != value.data() + value.size())
				return std::unexpected(ReadError::malformed);
			has_length = true;
		}
	}

	while (data.size() < body_start + body_size)
		if (!receive(client.fd(), deadline, data))
			return std::unexpected(ReadError::disconnected);
	request.body = data.substr(body_start, body_size);
	return request;
}

void Server::send_response(const Socket& client, const Response& response)
{
	std::string headers = "HTTP/1.1 " + std::to_string(response.status) + ' ';
	headers += reason(response.status);
	headers += "\r\nContent-Type: " + response.content_type;
	headers += "\r\nContent-Length: " + std::to_string(response.body.size());
	headers += "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n";
	if (send_all(client.fd(), headers))
		send_all(client.fd(), response.body);
}
} // namespace http
