#pragma once

// Blob Studio's link between the slicer and the blob planner.

#include "BlobPlanner.hpp"

namespace Slic3r {

class PrintObjectConfig;

// The planner settings of an object.
Blob::PlannerSettings blob_planner_settings(const PrintObjectConfig &config);

// Volume of a blob with multiplier 1 in a layer this tall, mm³.
double blob_volume(const PrintObjectConfig &config, double layer_height);

} // namespace Slic3r
