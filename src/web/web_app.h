#pragma once

#include "http.h"
#include "simulation.h"

#include <chrono>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <thread>

class WebApp
{
public:
	WebApp(Simulation& simulation, const std::filesystem::path& asset_root);
	http::Response operator()(const http::Request& request);

private:
	using Clock = std::chrono::steady_clock;

	struct Player
	{
		std::uint64_t id;
		Clock::time_point last_seen;
		std::optional<Point> cursor;
	};

	http::Response join();
	http::Response frame(std::string_view body);
	void run_simulation(std::stop_token stop);
	void publish_frame(const std::vector<Player>& players, std::uint64_t tick);

	Simulation& simulation_;
	const int width_;
	const int height_;
	std::map<std::string, http::Response> assets_;
	std::mutex mutex_; // Protects the session table and published snapshot, not the physics.
	std::map<std::string, Player, std::less<>> players_;
	std::string snapshot_;
	std::uint64_t next_id_ = 1;
	std::random_device random_;
	std::jthread simulation_thread_; // Stop and join before the other members are destroyed.
};
