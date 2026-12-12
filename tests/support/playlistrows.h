#pragma once

#include "playlist/playlistmodel.h"

inline QList<quint64> rows(const PlaylistModel &model)
{
    QList<quint64> ids;
    for (int i = 0; i < model.rowCount(); ++i) ids.append(model.idAt(i));
    return ids;
}
