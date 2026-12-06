#pragma once

class QString;

namespace SingleInstance {
int release(const QString &instances);
int running(const QString &instance);
}
