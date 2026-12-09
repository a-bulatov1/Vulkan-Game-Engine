#include <cstdlib>
#include <exception>
#include <iostream>

#include "ECS/coordinator.hpp"
#include "systems/renderSystem.h"

Coordinator coordinator;

int main() {
	try {
		Engine app;
		app.run();
	}
	catch (const std::exception &e) {
		std::cerr << e.what() << std::endl;
		return EXIT_FAILURE;
	}

	return EXIT_SUCCESS;
}