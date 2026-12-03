// Claves de camara de PC: win:<id>:<nombre>, usadas por CAMARITA y Seguimiento.
// Compila sin openFrameworks a proposito.
#include "../src/JPutils/jp_camera_key.h"
#include <cassert>
#include <cstdio>

int main() {
	int id = -1;
	std::string name;
	assert(!jp_camera_key::decode("/dev/v4l/by-id/usb-cam", id, name));
	assert(!jp_camera_key::decode("win:", id, name));
	assert(!jp_camera_key::decode("win:1:", id, name));
	assert(!jp_camera_key::decode("win:1x:Cam", id, name));
	assert(jp_camera_key::decode(jp_camera_key::encode(1, "Integrated Camera"), id, name));
	assert(id == 1 && name == "Integrated Camera");
	assert(jp_camera_key::decode(jp_camera_key::encode(0, "Cam: con dos puntos"), id, name));
	assert(id == 0 && name == "Cam: con dos puntos");
	assert(jp_camera_key::decode(jp_camera_key::encode(12, "Cam 12"), id, name));
	assert(id == 12 && name == "Cam 12");
	std::puts("PASS: camera keys");
	return 0;
}
