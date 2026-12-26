// A cleared test field still needs the source map's wall identities when
// saving. Represent absence on the field as a destroyed wall, just as load
// does, without substituting a different map or changing passability.
bool prepareRuntimeFlatTestWalls(RuntimeGameSessionState& state, std::string& error) {
    if (!resetRuntimeOverlayWallsForSavedProjection(state, error)) return false;
    for (auto& cell : state.world.accessTerrainCells()) {
        if (cell.overlayWall.health < 0) continue;
        cell.overlayWall.health = 0;
        clearRuntimeOverlayWallSprite(cell);
    }
    return true;
}
