#include "simulation.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <numbers>
#include <stdexcept>

namespace
{
constexpr int max_width = 256;
constexpr int max_height = 128;
constexpr std::size_t max_particles = 12'000;
constexpr float h = 1.1f; // Smoothing radius, in map cells.
constexpr float h2 = h * h;
constexpr float h5 = h2 * h2 * h;
constexpr float h8 = h2 * h2 * h2 * h2;
constexpr float pi = std::numbers::pi_v<float>;
constexpr float poly6 = 4 / (pi * h8);
constexpr float spiky_gradient = 30 / (pi * h5);
constexpr float rest_density = 4.0f; // Four unit-mass particles per filled cell.
constexpr float stiffness = 85.0f;
constexpr float viscosity = 9.0f;
constexpr float particle_radius = 0.13f;
constexpr float cursor_radius = 3.2f;
constexpr float cursor_force = 210.0f;
constexpr float max_speed = 18.0f;
constexpr float dt = 1.0f / Simulation::ticks_per_second;
} // namespace

Simulation::Simulation(const std::filesystem::path& map_path)
{
	std::ifstream file(map_path, std::ios::binary);
	if (!file)
		throw std::runtime_error("Cannot open map: " + map_path.string());

	std::vector<std::string> rows;
	std::string row;
	for (char cell; file.get(cell);)
	{
		if (cell == '\r' && file.peek() == '\n')
			continue;
		if (cell == '\n')
		{
			if (rows.size() == max_height)
				throw std::runtime_error("Map exceeds 128 rows");
			rows.push_back(row);
			row.clear();
			continue;
		}
		if (cell < ' ' || cell > '~')
			throw std::runtime_error("Map must contain printable ASCII, LF or CRLF");
		if (row.size() == max_width)
			throw std::runtime_error("Map exceeds 256 columns");
		row.push_back(cell);
	}
	if (file.bad())
		throw std::runtime_error("Could not read map: " + map_path.string());
	if (!row.empty())
	{
		if (rows.size() == max_height)
			throw std::runtime_error("Map exceeds 128 rows");
		rows.push_back(row);
	}
	for (const auto& line : rows)
		width_ = std::max(width_, static_cast<int>(line.size()));
	height_ = static_cast<int>(rows.size());
	if (width_ == 0)
		throw std::runtime_error("Map has no columns");

	walls_.assign(width_ * height_, ' ');
	for (int y = 0; y < height_; ++y)
	{
		for (int x = 0; x < static_cast<int>(rows[y].size()); ++x)
		{
			const char cell = rows[y][x];
			if (cell == '#')
				walls_[y * width_ + x] = '#';
			else if (cell != ' ')
			{
				if (particles_.size() + 4 > max_particles)
					throw std::runtime_error("Map exceeds 3000 filled water cells");
				for (float dy : {0.25f, 0.75f})
					for (float dx : {0.25f, 0.75f})
						particles_.push_back({.position = {x + dx, y + dy}, .velocity = {}, .acceleration = {}});
			}
		}
	}
	buckets_wide_ = static_cast<int>(std::ceil(width_ / h));
	buckets_high_ = static_cast<int>(std::ceil(height_ / h));
	bucket_heads_.resize(buckets_wide_ * buckets_high_);
	next_particle_.resize(particles_.size());
}

int Simulation::bucket_at(Point position) const
{
	return static_cast<int>(position.y / h) * buckets_wide_ + static_cast<int>(position.x / h);
}

void Simulation::rebuild_neighbors()
{
	std::ranges::fill(bucket_heads_, -1);
	for (int i = 0; i < static_cast<int>(particles_.size()); ++i)
	{
		int& head = bucket_heads_[bucket_at(particles_[i].position)];
		next_particle_[i] = head;
		head = i;
	}
}

template<class Visitor>
void Simulation::for_each_neighbor(Point position, Visitor visit) const
{
	const int bx = static_cast<int>(position.x / h);
	const int by = static_cast<int>(position.y / h);
	for (int y = std::max(0, by - 1); y <= std::min(buckets_high_ - 1, by + 1); ++y)
	{
		for (int x = std::max(0, bx - 1); x <= std::min(buckets_wide_ - 1, bx + 1); ++x)
		{
			for (int i = bucket_heads_[y * buckets_wide_ + x]; i != -1; i = next_particle_[i])
			{
				const Point delta = position - particles_[i].position;
				const float distance2 = delta.length_squared();
				if (distance2 < h2)
					visit(particles_[i], delta, distance2);
			}
		}
	}
}

void Simulation::tick(std::span<const Point> cursors)
{
	rebuild_neighbors();
	// SPH pass 1: sum the Poly6 density kernel and use a weakly compressible pressure law.
	for (auto& particle : particles_)
	{
		float density = 0;
		for_each_neighbor(particle.position, [&](const Particle&, Point, float distance2) {
			const float q = h2 - distance2;
			density += poly6 * q * q * q;
		});
		particle.density = density;
		// Non-negative pressure avoids artificial attraction at the free surface.
		particle.pressure = stiffness * std::max(0.0f, density - rest_density);
	}

	// SPH pass 2: symmetric pressure with a Spiky gradient, plus viscosity.
	for (auto& particle : particles_)
	{
		Point acceleration{0, 13.0f};
		for_each_neighbor(particle.position, [&](const Particle& other, Point delta, float distance2) {
			if (&other == &particle)
				return;
			const float distance = std::sqrt(distance2);
			const float q = h - distance;
			if (distance > 0.0001f)
			{
				const float pressure = particle.pressure / (particle.density * particle.density)
				                       + other.pressure / (other.density * other.density);
				acceleration = acceleration + delta * (pressure * spiky_gradient * q * q / distance);
			}
			acceleration = acceleration + (other.velocity - particle.velocity)
			                                   * (viscosity * q / (h * other.density));
		});
		for (Point cursor : cursors)
		{
			const Point delta = particle.position - cursor;
			const float distance2 = delta.length_squared();
			if (distance2 >= cursor_radius * cursor_radius)
				continue;
			const float distance = std::sqrt(distance2);
			const float falloff = 1 - distance / cursor_radius;
			const Point direction = distance > 0.0001f ? delta * (1 / distance) : Point{0, -1};
			acceleration = acceleration + direction * (cursor_force * falloff * falloff);
		}
		particle.acceleration = acceleration;
	}

	for (auto& particle : particles_)
	{
		particle.velocity = (particle.velocity + particle.acceleration * dt) * 0.999f;
		const float speed2 = particle.velocity.length_squared();
		if (speed2 > max_speed * max_speed)
			particle.velocity = particle.velocity * (max_speed / std::sqrt(speed2));
		move_axis(particle, true);
		move_axis(particle, false);
	}
}

bool Simulation::overlaps_wall(Point position) const
{
	const float left = position.x - particle_radius;
	const float right = position.x + particle_radius;
	const float top = position.y - particle_radius;
	const float bottom = position.y + particle_radius;
	if (left < 0 || right >= width_ || top < 0 || bottom >= height_)
		return true;
	for (int y = static_cast<int>(top); y <= static_cast<int>(bottom); ++y)
		for (int x = static_cast<int>(left); x <= static_cast<int>(right); ++x)
			if (walls_[y * width_ + x] == '#')
				return true;
	return false;
}

void Simulation::move_axis(Particle& particle, bool horizontal)
{
	float& velocity = horizontal ? particle.velocity.x : particle.velocity.y;
	const Point displacement = horizontal ? Point{velocity * dt, 0} : Point{0, velocity * dt};
	const Point destination = particle.position + displacement;
	if (!overlaps_wall(destination))
	{
		particle.position = destination;
		return;
	}

	// The speed cap keeps each step shorter than a wall cell. Approach the surface
	// along this axis, then reflect only the normal velocity so water can slide.
	float free = 0;
	float blocked = 1;
	for (int i = 0; i < 7; ++i)
	{
		const float middle = (free + blocked) * 0.5f;
		if (overlaps_wall(particle.position + displacement * middle))
			blocked = middle;
		else
			free = middle;
	}
	particle.position = particle.position + displacement * free;
	velocity *= -0.15f;
}

std::string Simulation::ascii_frame() const
{
	std::string frame = walls_;
	constexpr std::string_view glyphs = " .:oO@";
	for (const auto& particle : particles_)
	{
		const int x = static_cast<int>(particle.position.x);
		const int y = static_cast<int>(particle.position.y);
		char& cell = frame[y * width_ + x];
		const auto level = glyphs.find(cell);
		if (level < glyphs.size() - 1)
			cell = glyphs[level + 1];
	}
	return frame;
}
