#ifndef PRESENCE_TRANSPORT_FOLLOW_LOCAL_MESH_H
#define PRESENCE_TRANSPORT_FOLLOW_LOCAL_MESH_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Test-only reader for a runtime-generated TEMP cache. No game asset is embedded in this source.
class TransportFollowMesh
{
  public:
    bool Load(std::string const& path)
    {
        std::ifstream stream(path, std::ios::binary);
        std::array<char, 8> magic{};
        std::uint32_t count = 0;
        if (!stream.read(magic.data(), std::streamsize(magic.size())) ||
            std::string(magic.data(), magic.size()) != "PFMESH01" ||
            !stream.read(reinterpret_cast<char*>(&count), sizeof(count)) || !count || count > 100000)
            return false;
        _triangles.clear();
        _cells.clear();
        _triangles.reserve(count);
        for (std::uint32_t index = 0; index < count; ++index)
        {
            std::array<float, 9> values{};
            if (!stream.read(reinterpret_cast<char*>(values.data()), sizeof(values)))
                return false;
            for (float value : values)
                if (!std::isfinite(value))
                    return false;
            G3D::Vector3 first(values[0], values[1], values[2]);
            G3D::Vector3 second(values[3], values[4], values[5]);
            G3D::Vector3 third(values[6], values[7], values[8]);
            Triangle triangle{first,
                              second - first,
                              third - first,
                              {std::min({first.x, second.x, third.x}), std::min({first.y, second.y, third.y}),
                               std::min({first.z, second.z, third.z})},
                              {std::max({first.x, second.x, third.x}), std::max({first.y, second.y, third.y}),
                               std::max({first.z, second.z, third.z})}};
            _triangles.push_back(triangle);
            for (int x = Cell(triangle.low.x); x <= Cell(triangle.high.x); ++x)
                for (int y = Cell(triangle.low.y); y <= Cell(triangle.high.y); ++y)
                    _cells[{x, y}].push_back(index);
        }
        return stream.peek() == std::char_traits<char>::eof();
    }

    std::size_t TriangleCount() const
    {
        return _triangles.size();
    }

    bool IntersectRay(G3D::Ray const& ray, float& maximum) const
    {
        if (!std::isfinite(maximum) || maximum <= 0)
            return false;
        G3D::Vector3 end = ray.from + ray.dir * maximum;
        G3D::Vector3 low(std::min(ray.from.x, end.x), std::min(ray.from.y, end.y), std::min(ray.from.z, end.z));
        G3D::Vector3 high(std::max(ray.from.x, end.x), std::max(ray.from.y, end.y), std::max(ray.from.z, end.z));
        std::set<std::size_t> candidates;
        for (int x = Cell(low.x); x <= Cell(high.x); ++x)
            for (int y = Cell(low.y); y <= Cell(high.y); ++y)
                if (auto found = _cells.find({x, y}); found != _cells.end())
                    candidates.insert(found->second.begin(), found->second.end());
        bool hit = false;
        for (std::size_t index : candidates)
        {
            Triangle const& triangle = _triangles[index];
            if (triangle.low.x > high.x || triangle.high.x < low.x || triangle.low.y > high.y ||
                triangle.high.y < low.y || triangle.low.z > high.z || triangle.high.z < low.z)
                continue;
            G3D::Vector3 p = Cross(ray.dir, triangle.second);
            float determinant = Dot(triangle.first, p);
            if (std::fabs(determinant) < 1e-5f)
                continue;
            float factor = 1.0f / determinant;
            G3D::Vector3 s = ray.from - triangle.origin;
            float u = factor * Dot(s, p);
            if (u < 0 || u > 1)
                continue;
            G3D::Vector3 q = Cross(s, triangle.first);
            float v = factor * Dot(ray.dir, q);
            if (v < 0 || u + v > 1)
                continue;
            float distance = factor * Dot(triangle.second, q);
            if (distance > 0 && distance < maximum)
            {
                maximum = distance;
                hit = true;
            }
        }
        return hit;
    }

  private:
    struct Triangle
    {
        G3D::Vector3 origin;
        G3D::Vector3 first;
        G3D::Vector3 second;
        G3D::Vector3 low;
        G3D::Vector3 high;
    };

    static int Cell(float value)
    {
        return int(std::floor(value / 2.0f));
    }

    static float Dot(G3D::Vector3 const& a, G3D::Vector3 const& b)
    {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    }

    static G3D::Vector3 Cross(G3D::Vector3 const& a, G3D::Vector3 const& b)
    {
        return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    }

    std::vector<Triangle> _triangles;
    std::map<std::pair<int, int>, std::vector<std::size_t>> _cells;
};

#endif
