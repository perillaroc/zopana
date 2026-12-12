#pragma once

#include <QString>
#include <optional>

class QWidget;
class Player;
class PlayerActions;

namespace PlaybackDialogs {
std::optional<double> parseTime(const QString &text);
std::optional<double> gotoTime(QWidget *parent, double position, double duration);
void mediaInformation(QWidget *parent, const Player &player);
void shortcuts(QWidget *parent, const PlayerActions &actions);
QString timestamp(double seconds);
}
