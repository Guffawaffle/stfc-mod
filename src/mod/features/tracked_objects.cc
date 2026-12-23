// The game screens and widgets the shortcuts and labels look up through unity::Newest and unity::Instances. A class
// left out here is never found there.

#include "features/features.h"

#include "game/chat.h"
#include "game/fleet.h"
#include "game/inventory.h"
#include "game/navigation.h"
#include "game/officers.h"
#include "game/starbase.h"
#include "game/ui.h"
#include "game/viewers.h"

#include <unity/tracker.h>

namespace
{
bool fleet_mesh_selector_tracking = false;
bool inventory_list_tracking      = false;
bool inventory_popup_tracking     = false;
bool dock_visual_tracking = false, station_badge_tracking = false;

bool InstallObjectTracker()
{
  unity::Track<AllianceStarbaseObjectViewerWidget>();
  unity::Track<AnimatedRewardsScreenViewController>();
  unity::Track<ArmadaObjectViewerWidget>();
  // Pooled: bound and released rather than created and destroyed.
  unity::Track<ArtifactHallDetailsViewController>("OnDidBindCanvasContext", "OnAboutToReleaseCanvasContext");
  unity::Track<AssignShipsWidget>();
  unity::Track<CelestialObjectViewerWidget>();
  dock_visual_tracking = unity::Track<DrydockFleetVisuals>("Awake", "OnDestroy");
  unity::Track<ElementSelectorViewController>();
  unity::Track<EmbassyObjectViewer>();
  unity::Track<FleetBarViewController>();
  fleet_mesh_selector_tracking = unity::Track<FleetMeshSelector>();
  unity::Track<FullScreenChatViewController>();
  unity::Track<HousingObjectViewerWidget>();
  inventory_list_tracking = unity::Track<InventoryListViewController>();
  // A visible use popup can rebind in place. Track its lifetime and check visibility at press time.
  inventory_popup_tracking = unity::Track<InventoryUsePopupViewController>();
  unity::Track<MiningObjectViewerWidget>();
  unity::Track<MissionsObjectViewerWidget>();
  unity::Track<NavigationInteractionUIViewController>();
  unity::Track<OfficerAssignmentViewController>();
  unity::Track<PreScanTargetWidget>();
  unity::Track<ShipManagementScreenStateViewController>();
  unity::Track<ShipManagementViewController>();
  unity::Track<StarNodeObjectViewerWidget>();
  // Pooled: shown and hidden rather than created and destroyed.
  station_badge_tracking = unity::Track<StationFloatyDetailsWidget>("OnEnable", "OnDisable");
  // Each class is a set of its own and reports itself; the tracker serves whichever classes went in.
  return true;
}
} // namespace

bool FleetMeshSelectorTrackingAvailable()
{ return fleet_mesh_selector_tracking; }

bool InventoryListTrackingAvailable()
{ return inventory_list_tracking; }

bool InventoryPopupTrackingAvailable()
{ return inventory_popup_tracking; }

bool DockLetterTrackingAvailable()
{ return dock_visual_tracking && station_badge_tracking; }

const Feature kObjectTracker{"ObjectTracker", &Config::Patches::objecttracker, InstallObjectTracker};
