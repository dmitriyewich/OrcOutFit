#pragma once
#include <utility>

// Temporary texture changes must use the renderer's ref-counting setter: assigning
// a raw pointer lets a re-entrant foreign setter release the wrong texture.
// Ops owns the native exception barriers. Entries have explicit lifetimes so they
// can be stored in a vector and unwound from the game's SEH cleanup paths.
template<class Ops>
class OrcMaterialTextureOverride {
public:
    using Material = typename Ops::Material;
    using Texture = typename Ops::Texture;

    OrcMaterialTextureOverride() = default;
    OrcMaterialTextureOverride(const OrcMaterialTextureOverride&) = delete;
    OrcMaterialTextureOverride& operator=(const OrcMaterialTextureOverride&) = delete;
    OrcMaterialTextureOverride(OrcMaterialTextureOverride&& other) noexcept
        : material_(std::exchange(other.material_, nullptr)),
          original_(std::exchange(other.original_, nullptr)),
          replacement_(std::exchange(other.replacement_, nullptr)) {}
    OrcMaterialTextureOverride& operator=(OrcMaterialTextureOverride&& other) noexcept {
        if (this != &other) {
            End();
            material_ = std::exchange(other.material_, nullptr);
            original_ = std::exchange(other.original_, nullptr);
            replacement_ = std::exchange(other.replacement_, nullptr);
        }
        return *this;
    }

    bool Begin(Material* material, Texture* replacement) {
        if (material_ || !material || !replacement)
            return false;
        Texture* original = Ops::Current(material);
        if (!original || original == replacement)
            return false;
        if (!Ops::PinMaterial(material))
            return false;
        material_ = material;
        if (!Ops::PinTexture(original)) {
            End();
            return false;
        }
        original_ = original;
        if (!Ops::PinTexture(replacement)) {
            End();
            return false;
        }
        replacement_ = replacement;
        if (Ops::Current(material_) != original_ || !Ops::Set(material_, replacement_)) {
            End();
            return false;
        }
        return true;
    }

    void SetActive(bool active) {
        if (!material_ || !original_ || !replacement_)
            return;
        Texture* expected = active ? original_ : replacement_;
        Texture* desired = active ? replacement_ : original_;
        if (Ops::Current(material_) == expected)
            Ops::Set(material_, desired);
    }

    void End() {
        SetActive(false);
        if (replacement_) Ops::UnpinTexture(replacement_);
        if (original_) Ops::UnpinTexture(original_);
        if (material_) Ops::UnpinMaterial(material_);
        material_ = nullptr;
        original_ = nullptr;
        replacement_ = nullptr;
    }

private:
    Material* material_ = nullptr;
    Texture* original_ = nullptr;
    Texture* replacement_ = nullptr;
};
