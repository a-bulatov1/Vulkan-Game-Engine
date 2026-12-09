#pragma once

#include <bitset>
#include <cstdint>
#include <set>

using Entity = std::uint32_t;
const Entity MAX_ENTITIES = 5000;
using ComponentType = std::uint8_t;
const ComponentType MAX_COMPONENTS = 32;
using Signature = std::bitset<MAX_COMPONENTS>;

class System {
  public:
	std::set<Entity> entities;
};
