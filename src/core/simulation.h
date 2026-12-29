#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <vector>

struct Point
{
	float x = 0;
	float y = 0;

	Point operator+(Point other) const { return {x + other.x, y + other.y}; }
	Point operator-(Point other) const { return {x - other.x, y - other.y}; }
	Point operator*(float scale) const { return {x * scale, y * scale}; }
	float length_squared() const { return x * x + y * y; }
};

class Simulation
{
public:
	static constexpr int ticks_per_second = 120;

	explicit Simulation(const std::filesystem::path& map_path);

	int width() const { return width_; }
	int height() const { return height_; }
	std::size_t particle_count() const { return particles_.size(); }
	void tick(std::span<const Point> cursors);
	std::string ascii_frame() const;

private:
	struct Particle
	{
		Point position;
		Point velocity;
		Point acceleration;
		float density = 0;
		float pressure = 0;
	};

	void rebuild_neighbors();
	template<class Visitor>
	void for_each_neighbor(Point position, Visitor visit) const;
	int bucket_at(Point position) const;
	bool overlaps_wall(Point position) const;
	void move_axis(Particle& particle, bool horizontal);

	int width_ = 0;
	int height_ = 0;
	std::string walls_;
	std::vector<Particle> particles_;
	int buckets_wide_ = 0;
	int buckets_high_ = 0;
	std::vector<int> bucket_heads_;
	std::vector<int> next_particle_;
};
