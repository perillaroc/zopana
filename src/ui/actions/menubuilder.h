#pragma once

class PlayerActions;
class PlayerMenu;
class QMenu;

// The menu tree owns the submenus. Consumers keep references to the ones they update.
struct PlayerMenus {
    QMenu &recentFiles;
    QMenu &chapters;
    QMenu &rate;
    QMenu &rotation;
    QMenu &audioTracks;
    QMenu &audioDelay;
    QMenu &subtitleTracks;
    QMenu &subtitleDelay;
    QMenu &subtitleScale;
};

PlayerMenus buildPlayerMenus(PlayerMenu &menu, PlayerActions &actions);
