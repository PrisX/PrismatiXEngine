// The built-in UI types are registered in RegisterBuiltinUITypes (UITypeRegistry.cpp)
// by the functions below, one file per group of controls. These are their
// shared helpers; not part of the UI interface.
#pragma once

#include "Engine/Core/TypeRegistry.h"
#include "Engine/UI/Control.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace px::ui::builtin_types {

// Registers one type (RegisterBuiltinUITypes fills in what every type shares).
using AddType = std::function<void(TypeInfo)>;

void RegisterControlTypes(const AddType& add);
void RegisterLayoutTypes(const AddType& add);
void RegisterLabelAndButtonTypes(const AddType& add);
void RegisterMediaAndViewTypes(const AddType& add);
void RegisterInputTypes(const AddType& add);

// A failed property write (PXUI2501).
Status TypeError(std::string message);
// A sprite sheet path: relative, no '\' or ':' and no ".." segment.
bool SafeSpritePath(std::string_view path);
std::optional<double> GlyphNumber(const VariantObject& object, std::string_view name);

template <typename T>
T* As(Object& object) {
    return dynamic_cast<T*>(&object);
}
template <typename T>
const T* As(const Object& object) {
    return dynamic_cast<const T*>(&object);
}

// Typed properties: the getter and setter see the C++ type, the property the Variant.
PropertyInfo StringProperty(std::string name, std::string category,
                            std::function<std::string(const Object&)> get,
                            std::function<Status(Object&, std::string)> set);
PropertyInfo BoolProperty(std::string name, std::string category,
                          std::function<bool(const Object&)> get,
                          std::function<Status(Object&, bool)> set);
PropertyInfo NumberProperty(std::string name, std::string category,
                            std::function<double(const Object&)> get,
                            std::function<Status(Object&, double)> set);
PropertyInfo IntegerProperty(std::string name, std::string category,
                             std::function<std::int64_t(const Object&)> get,
                             std::function<Status(Object&, std::int64_t)> set);
PropertyInfo Vec2Property(std::string name, std::string category,
                          std::function<Vec2(const Object&)> get,
                          std::function<Status(Object&, Vec2)> set);
PropertyInfo ColorProperty(std::string name, std::string category,
                           std::function<Color(const Object&)> get,
                           std::function<Status(Object&, Color)> set);
// A Control size flag by its .pxui name ("ExpandFill", "Fill", "ShrinkCenter", ...).
std::string SizeFlagName(SizeFlag value);
bool ParseSizeFlag(std::string_view text, SizeFlag& output);

}  // namespace px::ui::builtin_types
