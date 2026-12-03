#pragma once
// Identidad de camara de PC para el pool de CAMARITA y para Seguimiento.
// Sin tipos de openFrameworks a proposito: la codificacion se prueba aparte.
#include <string>

namespace jp_camera_key {
inline std::string encode(int id, const std::string &name) {
	return "win:" + std::to_string(id) + ":" + name;
}
inline bool decode(const std::string &key, int &id, std::string &name) {
	const std::string prefix = "win:";
	if (key.rfind(prefix, 0) != 0) return false;
	const auto separator = key.find(':', prefix.size());
	if (separator == std::string::npos) return false;
	const std::string digits = key.substr(prefix.size(), separator - prefix.size());
	if (digits.empty() || digits.size() > 3) return false;
	int value = 0;
	for (char c : digits) {
		if (c < '0' || c > '9') return false;
		value = value * 10 + (c - '0');
	}
	id = value;
	name = key.substr(separator + 1);
	return !name.empty();
}
} // namespace jp_camera_key
