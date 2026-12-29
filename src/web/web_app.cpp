#include "web_app.h"

#include <charconv>
#include <cmath>
#include <format>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace
{
constexpr auto player_timeout = std::chrono::seconds(6);
constexpr std::size_t max_players = 32;
constexpr std::size_t token_length = 32;
constexpr auto timestep = std::chrono::nanoseconds(1'000'000'000 / Simulation::ticks_per_second);
constexpr int ticks_per_snapshot = 4;

http::Response load_asset(const std::filesystem::path& path, std::string type)
{
	std::ifstream file(path, std::ios::binary);
	if (!file)
		throw std::runtime_error("Cannot open web asset: " + path.string());
	std::ostringstream body;
	body << file.rdbuf();
	if (!body)
		throw std::runtime_error("Cannot read web asset: " + path.string());
	return {.content_type = std::move(type), .body = std::move(body).str()};
}

bool parse_coordinate(std::string_view text, float& coordinate)
{
	if (text.empty())
		return false;
	const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), coordinate);
	return error == std::errc{} && end == text.data() + text.size() && std::isfinite(coordinate);
}

http::Response json(std::string body)
{
	return {.content_type = "application/json", .body = std::move(body)};
}
} // namespace

WebApp::WebApp(Simulation& simulation, const std::filesystem::path& asset_root) :
	simulation_(simulation), width_(simulation.width()), height_(simulation.height())
{
	assets_.emplace("/", load_asset(asset_root / "index.html", "text/html; charset=utf-8"));
	assets_.emplace("/style.css", load_asset(asset_root / "style.css", "text/css; charset=utf-8"));
	assets_.emplace("/app.js", load_asset(asset_root / "app.js", "text/javascript; charset=utf-8"));
	publish_frame({}, 0);
	simulation_thread_ = std::jthread([this](std::stop_token stop) { run_simulation(stop); });
}

http::Response WebApp::operator()(const http::Request& request)
{
	if (request.method == "GET")
	{
		if (const auto asset = assets_.find(request.path); asset != assets_.end())
			return asset->second;
	}
	if (request.method == "POST")
	{
		if (request.path == "/api/join" && request.body.empty())
			return join();
		if (request.path == "/api/frame")
			return frame(request.body);
	}
	return {.status = 404, .body = "Not found"};
}

http::Response WebApp::join()
{
	const std::lock_guard lock(mutex_);
	if (players_.size() >= max_players)
		return {.status = 503, .body = "World is full"};

	std::string token;
	do
	{
		token = std::format("{:08x}{:08x}{:08x}{:08x}", random_(), random_(), random_(), random_());
	} while (players_.contains(token));
	const auto id = next_id_++;
	players_.emplace(token, Player{id, Clock::now(), std::nullopt});
	return json(std::format(R"({{"id":{},"token":"{}"}})", id, token));
}

http::Response WebApp::frame(std::string_view body)
{
	if (body.size() <= token_length || body[token_length] != ' ')
		return {.status = 400, .body = "Expected a session token followed by coordinates or '-'"};
	const auto token = body.substr(0, token_length);
	body.remove_prefix(token_length + 1);

	std::optional<Point> cursor;
	if (body != "-")
	{
		const auto separator = body.find(' ');
		Point point;
		if (separator == body.npos || !parse_coordinate(body.substr(0, separator), point.x) ||
		    !parse_coordinate(body.substr(separator + 1), point.y) ||
		    point.x < 0 || point.y < 0 || point.x >= width_ || point.y >= height_)
			return {.status = 400, .body = "Cursor must be inside the world"};
		cursor = point;
	}

	const std::lock_guard lock(mutex_);
	const auto player = players_.find(token);
	if (player == players_.end())
		return {.status = 404, .body = "Session expired"};
	player->second.cursor = cursor;
	player->second.last_seen = Clock::now();
	return json(snapshot_);
}

void WebApp::run_simulation(std::stop_token stop)
{
	std::vector<Player> players;
	std::vector<Point> cursors;
	players.reserve(max_players);
	cursors.reserve(max_players);
	auto next_tick = Clock::now();
	std::uint64_t tick = 0;
	while (!stop.stop_requested())
	{
		// Each batch uses the same set of input positions as the frame it publishes.
		if (tick % ticks_per_snapshot == 0)
		{
			const auto now = Clock::now();
			players.clear();
			cursors.clear();
			const std::lock_guard lock(mutex_);
			std::erase_if(players_, [now](const auto& entry) {
				return now - entry.second.last_seen >= player_timeout;
			});
			for (const auto& [token, player] : players_)
			{
				players.push_back(player);
				if (player.cursor)
					cursors.push_back(*player.cursor);
			}
		}
		simulation_.tick(cursors);
		if (++tick % ticks_per_snapshot == 0)
			publish_frame(players, tick);

		next_tick += timestep;
		const auto now = Clock::now();
		if (next_tick + 4 * timestep < now)
			next_tick = now; // Avoid an unbounded catch-up loop on an overloaded host.
		std::this_thread::sleep_until(next_tick);
	}
}

void WebApp::publish_frame(const std::vector<Player>& players, std::uint64_t tick)
{
	// ascii_frame contains only spaces, walls and water glyphs: no JSON escaping is needed.
	std::string snapshot = std::format(
		R"({{"width":{},"height":{},"tick":{},"particles":{},"cells":"{}","online":{},"cursors":[)",
		width_, height_, tick, simulation_.particle_count(), simulation_.ascii_frame(), players.size());
	bool first = true;
	for (const auto& player : players)
	{
		if (!player.cursor)
			continue;
		if (!first)
			snapshot += ',';
		first = false;
		snapshot += std::format(R"({{"id":{},"x":{},"y":{}}})", player.id, player.cursor->x, player.cursor->y);
	}
	snapshot += "]}";
	const std::lock_guard lock(mutex_);
	snapshot_ = std::move(snapshot);
}
