#include "BrushStudioModel.h"

#include "PlatformFileAccess.h"

#include "../brush/BrushEvaluator.h"
#include "../canvas/MemoryAvailability.h"
#include "drawing/DigitalBrushCapabilities.h"

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QTransform>
#include <QImageReader>
#include <QLocale>
#include <QTemporaryDir>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>

namespace komapaint {
namespace {

using brush::BrushComponent;
using brush::BrushDocument;
using brush::ComponentBlend;
using brush::ComponentKind;
using brush::Engine;
using brush::SelectionMode;

bool isMaskSource(ComponentKind kind);

QString unitName(brush::ParameterUnit unit) {
    switch (unit) {
    case brush::ParameterUnit::Percent: return QStringLiteral("%");
    case brush::ParameterUnit::Pixels: return QStringLiteral("px");
    case brush::ParameterUnit::Degrees: return QStringLiteral("\u00b0");
    case brush::ParameterUnit::Ratio: return QStringLiteral("%"); // 100 is 1:1 in the registry
    case brush::ParameterUnit::Unit: break;
    }
    return QString();
}

const char* controlName(brush::ControlType control) {
    switch (control) {
    case brush::ControlType::Number: return "number";
    case brush::ControlType::Toggle: return "toggle";
    case brush::ControlType::Choice: return "choice";
    case brush::ControlType::Curve: return "curve";
    case brush::ControlType::Slider: break;
    }
    return "slider";
}

QString blendName(ComponentBlend blend) {
    return QString::fromUtf8(brush::toString(blend));
}

// Kind names for the UI. A component kind is data, so the list comes from the
// same toString() the file format uses instead of being typed out again here.
const ComponentKind kComponentKinds[] = {
    ComponentKind::Tip,        ComponentKind::Image,       ComponentKind::Texture,
    ComponentKind::AlphaMask,  ComponentKind::GrayscaleMask, ComponentKind::ColourImage,
    ComponentKind::ProceduralShape, ComponentKind::Particle, ComponentKind::BristleGroup,
    ComponentKind::Pattern,    ComponentKind::Sequence,
};

const SelectionMode kSelectionModes[] = {
    SelectionMode::All,      SelectionMode::Random, SelectionMode::Weighted,
    SelectionMode::Sequence, SelectionMode::Alternating, SelectionMode::Combination,
};

// There is one source of truth for each setting. Registry percentages are
// views of the component's fractions and scale factors, not another bag of
// values that the evaluator might never read.
struct TransformSetting {
    const char* key;
    const char* parameter;
    double brush::ComponentTransform::* field;
    double units;
};
constexpr TransformSetting kTransformSettings[] = {
    {"offsetX", "component-offset-x", &brush::ComponentTransform::offsetX, 1.0},
    {"offsetY", "component-offset-y", &brush::ComponentTransform::offsetY, 1.0},
    {"rotation", "component-rotation", &brush::ComponentTransform::rotationDegrees, 1.0},
    {"scale", "component-scale", &brush::ComponentTransform::scale, 100.0},
    {"aspect", "component-aspect", &brush::ComponentTransform::aspect, 100.0},
};

bool hasPositiveWeight(const BrushDocument& doc, const brush::ComponentGroup& group,
                       std::string_view except = {}) {
    return std::ranges::any_of(group.members, [&](const std::string& id) {
        const auto* component = doc.component(id);
        return component && id != except && component->weight > 0.0;
    });
}

int kindIndex(ComponentKind kind) {
    for (int i = 0; i < int(std::size(kComponentKinds)); ++i) {
        if (kComponentKinds[i] == kind) return i;
    }
    return 0;
}

QString componentKindLabel(ComponentKind kind) {
    switch (kind) {
    case ComponentKind::Tip:             return BrushStudioModel::tr("Tip mask");
    case ComponentKind::Image:           return BrushStudioModel::tr("Image");
    case ComponentKind::Texture:         return BrushStudioModel::tr("Texture");
    case ComponentKind::AlphaMask:       return BrushStudioModel::tr("Alpha mask");
    case ComponentKind::GrayscaleMask:  return BrushStudioModel::tr("Grayscale mask");
    case ComponentKind::ColourImage:     return BrushStudioModel::tr("Colour image");
    case ComponentKind::ProceduralShape: return BrushStudioModel::tr("Procedural tip");
    case ComponentKind::Particle:        return BrushStudioModel::tr("Particle");
    case ComponentKind::BristleGroup:    return BrushStudioModel::tr("Bristle group");
    case ComponentKind::Pattern:         return BrushStudioModel::tr("Pattern");
    case ComponentKind::Sequence:        return BrushStudioModel::tr("Sequence");
    }
    return {};
}

QString componentKindDescription(ComponentKind kind) {
    switch (kind) {
    case ComponentKind::Tip:             return BrushStudioModel::tr("A grayscale shape that controls the outline of the mark.");
    case ComponentKind::Image:           return BrushStudioModel::tr("A grayscale image used as the body of a mark, such as a scanned texture or drawn tip.");
    case ComponentKind::Texture:         return BrushStudioModel::tr("A reusable grain or pattern. Attach it as a mask to break up marks or use it as a texture source.");
    case ComponentKind::AlphaMask:       return BrushStudioModel::tr("A transparent-to-opaque image that hides parts of another mark.");
    case ComponentKind::GrayscaleMask:   return BrushStudioModel::tr("A grayscale image whose light values keep paint and dark values hide it.");
    case ComponentKind::ColourImage:     return BrushStudioModel::tr("A full-colour stamp, such as a leaf, petal or painted dab.");
    case ComponentKind::ProceduralShape: return BrushStudioModel::tr("A ready-made tip shape drawn by the engine instead of a stored image.");
    case ComponentKind::Particle:        return BrushStudioModel::tr("A mark emitted as separate particles for spray, smoke or debris.");
    case ComponentKind::BristleGroup:    return BrushStudioModel::tr("A bundle of bristle marks that separates and spreads under pressure.");
    case ComponentKind::Pattern:         return BrushStudioModel::tr("A repeating tile used as texture across the mark.");
    case ComponentKind::Sequence:        return BrushStudioModel::tr("A series of images advanced along a stroke, like an animated stamp.");
    }
    return {};
}

QString selectionModeDescription(SelectionMode mode) {
    switch (mode) {
    case SelectionMode::All:         return BrushStudioModel::tr("Every mark in the group is drawn at each stamp.");
    case SelectionMode::Random:      return BrushStudioModel::tr("One mark is chosen at random for each stamp.");
    case SelectionMode::Weighted:    return BrushStudioModel::tr("One mark is chosen at random, with heavier marks appearing more often.");
    case SelectionMode::Sequence:    return BrushStudioModel::tr("Marks are drawn in order, advancing along the stroke.");
    case SelectionMode::Alternating: return BrushStudioModel::tr("Marks take turns from stamp to stamp.");
    case SelectionMode::Combination: return BrushStudioModel::tr("A requested number of different marks is chosen together at each stamp.");
    }
    return {};
}

QString blendDescription(ComponentBlend blend) {
    switch (blend) {
    case ComponentBlend::Normal:  return BrushStudioModel::tr("Place this mark over the paint below it.");
    case ComponentBlend::Multiply:return BrushStudioModel::tr("Darken by multiplying the mark with the paint below, like coloured glass.");
    case ComponentBlend::Screen:  return BrushStudioModel::tr("Lighten by screening the mark over the paint below.");
    case ComponentBlend::Overlay: return BrushStudioModel::tr("Increase contrast by mixing multiply and screen according to the paint below.");
    case ComponentBlend::Height:  return BrushStudioModel::tr("Apply the mark height to realistic paint. Available in the Realistic renderer only.");
    case ComponentBlend::Mask:    return BrushStudioModel::tr("Use the mark only as a mask. Available in the Realistic renderer only.");
    }
    return {};
}

bool isTexture(ComponentKind kind) {
    return kind == ComponentKind::Texture || kind == ComponentKind::Pattern;
}

std::string newDraftId() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
}

QString texturePlacementLabel(brush::TexturePlacement placement) {
    switch (placement) {
    case brush::TexturePlacement::Stroke: return BrushStudioModel::tr("Follows the stroke");
    case brush::TexturePlacement::Canvas: return BrushStudioModel::tr("Fixed on the canvas");
    case brush::TexturePlacement::Tip: break;
    }
    return BrushStudioModel::tr("Follows each stamp");
}

QString textureBlendLabel(ComponentBlend blend) {
    switch (blend) {
    case ComponentBlend::Screen: return BrushStudioModel::tr("Light grain breaks paint");
    case ComponentBlend::Overlay: return BrushStudioModel::tr("Crisp grain");
    case ComponentBlend::Normal: return BrushStudioModel::tr("Soft grain");
    case ComponentBlend::Multiply: break;
    default: break;
    }
    return BrushStudioModel::tr("Dark grain breaks paint");
}

// Small, useful starter textures. They are ordinary grayscale resources, so
// they save, share and install through exactly the same path as an import.
QImage builtInTexture(const QString& kind) {
    QImage image(256, 256, QImage::Format_Grayscale8);
    if (image.isNull()) return {};
    auto hash = [](int x, int y, std::uint32_t seed) {
        std::uint32_t n = std::uint32_t(x) * 0x8da6b343U ^ std::uint32_t(y) * 0xd8163841U ^ seed * 0x9e3779b9U;
        n ^= n >> 13; n *= 0x85ebca6bU; n ^= n >> 16; return n;
    };
    for (int y = 0; y < image.height(); ++y) {
        auto* row = image.scanLine(y);
        for (int x = 0; x < image.width(); ++x) {
            double value = 0.0;
            if (kind == QStringLiteral("paper")) {
                const double fine = (hash(x, y, 3U) & 255U) / 255.0;
                const double fibre = (hash(x / 3, y, 11U) & 255U) / 255.0;
                value = 0.30 + 0.42 * fine + 0.28 * fibre;
            } else if (kind == QStringLiteral("canvas")) {
                const double warp = 0.5 + 0.5 * std::sin(x * 0.42 + 0.9 * std::sin(y * 0.05));
                const double weft = 0.5 + 0.5 * std::sin(y * 0.42 + 0.9 * std::sin(x * 0.05));
                value = 0.18 + 0.55 * std::max(warp, weft) + 0.12 * ((hash(x, y, 7U) & 255U) / 255.0);
            } else if (kind == QStringLiteral("speckle")) {
                const double grain = (hash(x, y, 23U) & 255U) / 255.0;
                const double cell = (hash(x / 2, y / 2, 29U) & 255U) / 255.0;
                value = std::clamp((grain * 0.65 + cell * 0.35 - 0.30) * 2.2, 0.0, 1.0);
            } else if (kind == QStringLiteral("mottle")) {
                const double low = (hash(x / 7, y / 7, 41U) & 255U) / 255.0;
                const double mid = (hash(x / 2, y / 2, 43U) & 255U) / 255.0;
                value = 0.35 + 0.45 * low + 0.20 * mid;
            } else {
                return {};
            }
            row[x] = std::uint8_t(std::clamp(std::lround(value * 255.0), 0L, 255L));
        }
    }
    return image;
}

brush::BrushResource textureResourceFromImage(const QImage& image, const QString& name) {
    brush::BrushResource resource;
    resource.name = name.toStdString();
    resource.width = image.width();
    resource.height = image.height();
    // Keep a colour or transparent source intact. The renderer reads its
    // brightness and alpha as texture coverage, so importing never has to
    // discard the artist's source pixels or colour depth.
    if (image.format() == QImage::Format_Grayscale8) {
        resource.kind = brush::ResourceKind::Grayscale8;
        const auto bytes = resource.expectedBytes();
        std::vector<std::uint8_t> buffer(bytes);
        for (int row = 0; row < image.height(); ++row)
            std::memcpy(buffer.data() + std::size_t(row) * std::size_t(image.width()),
                        image.constScanLine(row), std::size_t(image.width()));
        resource.setPixels(std::move(buffer));
        return resource;
    }
    const auto rgba = image.convertToFormat(QImage::Format_RGBA8888);
    resource.kind = brush::ResourceKind::Rgba8;
    const auto bytes = resource.expectedBytes();
    std::vector<std::uint8_t> buffer(bytes);
    for (int row = 0; row < rgba.height(); ++row)
        std::memcpy(buffer.data() + std::size_t(row) * std::size_t(rgba.width()) * 4,
                    rgba.constScanLine(row), std::size_t(rgba.width()) * 4);
    resource.setPixels(std::move(buffer));
    return resource;
}

BrushDocument defaultDraft() {
    BrushDocument document;
    document.name = "Untitled brush";
    document.id = newDraftId();
    // A brush you can paint with before you change anything: one procedural tip
    // and one generator, which is what the model's own migration produces.
    BrushComponent tip;
    tip.id = "c1";
    tip.name = "Tip";
    tip.kind = ComponentKind::ProceduralShape;
    tip.parameters.set("tip-shape", 0.0);
    document.addComponent(std::move(tip));
    brush::BrushGenerator generator;
    generator.id = "n1";
    generator.kind = brush::GeneratorKind::Continuous;
    document.addGenerator(std::move(generator));
    // Marker-friendly common controls: the five essentials plus the two tip
    // angles that make a flat nib behave like a marker. These are exposure
    // declarations only; no brush value is changed.
    int order = 0;
    for (const std::string_view key : drawing::recommendedDigitalControls()) {
        brush::ExposedProperty property;
        property.parameter = std::string(key);
        property.order = order++;
        document.expose(std::move(property));
    }
    return document;
}

} // namespace

BrushStudioModel::BrushStudioModel(QObject* parent)
    : BrushStudioModel(parent, [](void*, std::size_t bytes) noexcept { return systemMemoryAvailable(bytes); }, nullptr) {}

BrushStudioModel::BrushStudioModel(QObject* parent, MemoryCheck check, void* context)
    : QObject(parent), m_document(defaultDraft()), m_selectedIndex(0), m_memoryCheck(check), m_memoryContext(context) {}

// ---- document ---------------------------------------------------------------

bool BrushStudioModel::setDocument(const BrushDocument& document) {
    return edit("Open brush", [&] {
        m_document = document;
        m_selectedIndex = m_document.components.empty() ? -1 : 0;
        m_selectedTextureId = m_document.textureLayers.empty() ? QString{}
            : QString::fromStdString(m_document.textureLayers.front().id);
        m_tipOriginals.clear();
    }, EditMode::Replace, &document);
}

bool BrushStudioModel::setDocument(BrushDocument&& document) {
    return replaceDocument(std::move(document), EditMode::Replace);
}

bool BrushStudioModel::replaceDocument(BrushDocument&& document, EditMode mode, const char* label) {
    return edit(label, [&] {
        m_document = std::move(document);
        m_selectedIndex = m_document.components.empty() ? -1 : 0;
        m_selectedTextureId = m_document.textureLayers.empty() ? QString{}
            : QString::fromStdString(m_document.textureLayers.front().id);
        m_tipOriginals.clear();
    }, mode);
}

bool BrushStudioModel::load(const QString& path) {
    BrushDocument loaded;
    brush::DecodeResult result;
    std::string failure;
    if (!brush::loadBrushFile(QFileInfo(path).filesystemAbsoluteFilePath(), &loaded,
                              &result, &failure)) {
        fail(QString::fromStdString(failure.empty() ? result.error : failure));
        return false;
    }
    return replaceDocument(std::move(loaded), EditMode::LoadSaved);
}

bool BrushStudioModel::writeBrush(const QString& path) {
    std::string failure;
    if (!brush::saveBrushFile(QFileInfo(path).filesystemAbsoluteFilePath(), m_document, &failure)) {
        return fail(QString::fromStdString(failure));
    }
    return true;
}

bool BrushStudioModel::save(const QString& path) {
    if (!writeBrush(path)) return false;
    commitStep();
    markSaved();
    clearError();
    emit documentChanged();
    return true;
}

bool BrushStudioModel::newDraft() try {
    return replaceDocument(defaultDraft(), EditMode::Replace, "New brush");
} catch (const std::bad_alloc&) { return historyMemoryError(); }

bool BrushStudioModel::duplicateDraft() {
    // Reuse the checkpoint made by edit(); pixel resources remain shared.
    return edit("Duplicate brush", [this] {
        m_document.id = newDraftId();
        m_document.name = tr("%1 copy").arg(name()).toStdString();
    }, EditMode::Replace);
}

bool BrushStudioModel::openDraft(const QUrl& url) {
    QString error;
    const QString path = platform::FileAccess::materializeForRead(
        url.toString(QUrl::FullyEncoded), &error);
    if (path.isEmpty()) return fail(error);
    return load(path);
}

bool BrushStudioModel::saveDraft(const QUrl& url) {
    const QString target = platform::FileAccess::normalizedPath(
        url.toString(QUrl::FullyEncoded));
    if (target.isEmpty()) return fail(tr("Choose a brush file destination."));
    if (!platform::FileAccess::isContentUri(target)) return save(target);
    // SAF has no atomic replace. Serialize into a private staging file first,
    // then publish only after the complete .kb was written successfully.
    QTemporaryDir staging;
    if (!staging.isValid())
        return fail(tr("The brush file could not be prepared for saving."));
    const QString local = staging.filePath(QStringLiteral("draft.kb"));
    if (!writeBrush(local)) return false;
    QString error;
    if (!platform::FileAccess::copyToContentUri(local, target, &error)) return fail(error);
    commitStep();
    markSaved();
    clearError();
    return true;
}

bool BrushStudioModel::exportDraft(const QUrl& url) {
    const QString target = platform::FileAccess::normalizedPath(
        url.toString(QUrl::FullyEncoded));
    if (target.isEmpty()) return fail(tr("Choose a brush file destination for the copy."));
    if (!platform::FileAccess::isContentUri(target)) {
        if (!writeBrush(target)) return false;
        clearError();
        return true;
    }
    QTemporaryDir staging;
    if (!staging.isValid())
        return fail(tr("The brush copy could not be prepared for saving."));
    const QString local = staging.filePath(QStringLiteral("copy.kb"));
    if (!writeBrush(local)) return false;
    QString error;
    if (!platform::FileAccess::copyToContentUri(local, target, &error)) return fail(error);
    clearError();
    return true;
}

void BrushStudioModel::setName(const QString& value) {
    if (value.trimmed().isEmpty()) {
        fail(tr("A brush needs a name."));
        return;
    }
    if (name() == value) return;
    edit("Rename brush", [this, &value] { m_document.name = value.toStdString(); });
}

QString BrushStudioModel::engine() const {
    return QString::fromUtf8(brush::toString(m_document.engine));
}

void BrushStudioModel::setEngine(const QString& value) {
    Engine parsed = m_document.engine;
    if (!brush::parseEngine(value.toStdString(), &parsed) || parsed == m_document.engine) return;
    edit("Change engine", [this, parsed] { m_document.engine = parsed; });
}

void BrushStudioModel::setDescription(const QString& value) {
    if (description() == value) return;
    edit("Describe brush", [this, value] { m_document.description = value.toStdString(); });
}

// ---- components -------------------------------------------------------------

QVariantMap BrushStudioModel::componentRow(int index) const {
    if (index < 0 || index >= componentCount()) return {};
    const auto& component = m_document.components[static_cast<std::size_t>(index)];
    QVariantMap map;
    map.insert(QStringLiteral("index"), index);
    map.insert(QStringLiteral("id"), QString::fromStdString(component.id));
    map.insert(QStringLiteral("name"), QString::fromStdString(component.name));
    map.insert(QStringLiteral("kind"), kindIndex(component.kind));
    map.insert(QStringLiteral("kindName"), QString::fromUtf8(brush::toString(component.kind)));
    map.insert(QStringLiteral("kindLabel"), componentKindLabel(component.kind));
    map.insert(QStringLiteral("texture"), isTexture(component.kind));
    map.insert(QStringLiteral("colour"), component.kind == ComponentKind::ColourImage);
    const auto* resource = m_document.resource(component.resourceId);
    map.insert(QStringLiteral("resourceWidth"), resource ? resource->width : 0);
    map.insert(QStringLiteral("resourceHeight"), resource ? resource->height : 0);
    map.insert(QStringLiteral("resourceFormat"), resource ? QString::fromUtf8(brush::toString(resource->kind)) : QString{});
    map.insert(QStringLiteral("visible"), component.visible);
    map.insert(QStringLiteral("opacity"), component.opacity);
    map.insert(QStringLiteral("blend"), int(component.blend));
    map.insert(QStringLiteral("blendName"), blendName(component.blend));
    map.insert(QStringLiteral("erases"), component.erases);
    map.insert(QStringLiteral("weight"), component.weight);
    map.insert(QStringLiteral("groupId"), QString::fromStdString(component.groupId));
    map.insert(QStringLiteral("resourceId"), QString::fromStdString(component.resourceId));
    map.insert(QStringLiteral("maskId"), QString::fromStdString(component.maskComponentId));
    map.insert(QStringLiteral("offsetX"), component.transform.offsetX);
    map.insert(QStringLiteral("offsetY"), component.transform.offsetY);
    map.insert(QStringLiteral("rotation"), component.transform.rotationDegrees);
    map.insert(QStringLiteral("scale"), component.transform.scale);
    map.insert(QStringLiteral("aspect"), component.transform.aspect);
    map.insert(QStringLiteral("flipX"), component.transform.flipX);
    map.insert(QStringLiteral("flipY"), component.transform.flipY);
    map.insert(QStringLiteral("selected"), index == m_selectedIndex);
    map.insert(QStringLiteral("supported"), drawing::digitalSupportsComponentKind(component.kind));
    map.insert(QStringLiteral("supportReason"), QString::fromStdString(
        drawing::digitalComponentReason(m_document, component.id)));
    map.insert(QStringLiteral("blendSupported"), drawing::digitalSupportsBlend(component.blend));
    map.insert(QStringLiteral("blendReason"), QString::fromStdString(
        drawing::digitalBlendReason(component.blend)));
    return map;
}

QVariantList BrushStudioModel::components() const {
    QVariantList list;
    list.reserve(componentCount());
    for (int index = 0; index < componentCount(); ++index) list.append(componentRow(index));
    return list;
}

QVariantMap BrushStudioModel::selectedComponent() const { return componentRow(m_selectedIndex); }

const BrushComponent* BrushStudioModel::selectedComponentData() const {
    return m_selectedIndex >= 0 && m_selectedIndex < componentCount()
        ? &m_document.components[static_cast<std::size_t>(m_selectedIndex)] : nullptr;
}

const brush::BrushResource* BrushStudioModel::selectedResource() const {
    const auto* selected = selectedComponentData();
    return selected ? m_document.resource(selected->resourceId) : nullptr;
}

int BrushStudioModel::hiddenComponentCount() const {
    return static_cast<int>(std::ranges::count_if(m_document.components, [](const auto& item) { return !item.visible; }));
}

bool BrushStudioModel::selectComponentInMode(const QString& mode) {
    if (mode != QStringLiteral("tip") && mode != QStringLiteral("texture")) return false;
    const bool texture = mode == QStringLiteral("texture");
    if (const auto* selected = selectedComponentData(); selected && isTexture(selected->kind) == texture) return true;
    for (int index = 0; index < componentCount(); ++index) {
        if (isTexture(m_document.components[static_cast<std::size_t>(index)].kind) == texture) {
            setSelectedIndex(index);
            return true;
        }
    }
    return false;
}

QVariantList BrushStudioModel::groups() const {
    QVariantList list;
    list.reserve(int(m_document.groups.size()));
    for (const auto& group : m_document.groups) {
        QVariantMap map;
        map.insert(QStringLiteral("id"), QString::fromStdString(group.id));
        map.insert(QStringLiteral("name"), QString::fromStdString(group.name));
        map.insert(QStringLiteral("mode"), int(group.mode));
        map.insert(QStringLiteral("modeName"), QString::fromUtf8(brush::toString(group.mode)));
        map.insert(QStringLiteral("membersPerStamp"), group.membersPerStamp);
        map.insert(QStringLiteral("memberCount"), int(m_document.groupMembers(group.id).size()));
        map.insert(QStringLiteral("parentId"), QString::fromStdString(group.parentGroupId));
        list.append(map);
    }
    return list;
}

QVariantList BrushStudioModel::maskCandidates() const {
    QVariantList list;
    for (const auto& component : m_document.components) {
        if (!isMaskSource(component.kind)) continue;
        list.append(QVariantMap{
            {QStringLiteral("id"), QString::fromStdString(component.id)},
            {QStringLiteral("name"), QString::fromStdString(component.name)},
            {QStringLiteral("kindLabel"), componentKindLabel(component.kind)},
        });
    }
    return list;
}

QVariantList BrushStudioModel::componentKinds() const {
    QVariantList list;
    for (ComponentKind kind : kComponentKinds) {
        // Offer only what the production Digital renderer can paint. Existing
        // unsupported components remain in the document and are preserved.
        if (!drawing::digitalSupportsComponentKind(kind)) continue;
        QVariantMap map;
        map.insert(QStringLiteral("value"), kindIndex(kind));
        map.insert(QStringLiteral("name"), QString::fromUtf8(brush::toString(kind)));
        map.insert(QStringLiteral("label"), componentKindLabel(kind));
        map.insert(QStringLiteral("description"), componentKindDescription(kind));
        list.append(map);
    }
    return list;
}

QVariantList BrushStudioModel::componentBlends() const {
    QVariantList list;
    // Only blends the native renderer consumes are offered. An existing
    // unsupported blend is retained in the document but is not a choice.
    for (int raw = 0; raw <= int(ComponentBlend::Mask); ++raw) {
        const auto blend = static_cast<ComponentBlend>(raw);
        if (!drawing::digitalSupportsBlend(blend)) continue;
        QString label = blendName(blend);
        if (!label.isEmpty()) label[0] = label[0].toUpper();
        list.append(QVariantMap{{QStringLiteral("value"), int(blend)},
                                {QStringLiteral("label"), label},
                                {QStringLiteral("description"), blendDescription(blend)}});
    }
    return list;
}

QVariantList BrushStudioModel::selectionModes() const {
    QVariantList list;
    for (SelectionMode mode : kSelectionModes) {
        QVariantMap map;
        map.insert(QStringLiteral("value"), int(mode));
        map.insert(QStringLiteral("name"), QString::fromUtf8(brush::toString(mode)));
        QString label = QString::fromUtf8(brush::toString(mode));
        if (!label.isEmpty()) label[0] = label[0].toUpper();
        map.insert(QStringLiteral("label"), label);
        map.insert(QStringLiteral("description"), selectionModeDescription(mode));
        list.append(map);
    }
    return list;
}

QString BrushStudioModel::selectedId() const {
    if (m_selectedIndex < 0 ||
        std::size_t(m_selectedIndex) >= m_document.components.size()) {
        return QString();
    }
    return QString::fromStdString(m_document.components[std::size_t(m_selectedIndex)].id);
}

int BrushStudioModel::selectedIndex() const { return m_selectedIndex; }

void BrushStudioModel::setSelectedIndex(int index) {
    const int bounded = (index >= 0 && std::size_t(index) < m_document.components.size())
        ? index : -1;
    if (bounded == m_selectedIndex) return;
    m_selectedIndex = bounded;
    emit selectionChanged();
    emit componentsChanged();
}

namespace {

// Kinds that paint pixels need pixels. A row that exists but cannot be saved is
// a trap, so the Studio starts them from a soft round mask the artist replaces.
bool kindNeedsPixels(ComponentKind kind) {
    switch (kind) {
    case ComponentKind::ProceduralShape:
    case ComponentKind::Particle:
    case ComponentKind::BristleGroup:
        return false;
    default:
        return true;
    }
}

bool isColourStamp(ComponentKind kind) {
    return kind == ComponentKind::Image || kind == ComponentKind::ColourImage;
}

bool isMaskSource(ComponentKind kind) {
    return kind == ComponentKind::Texture || kind == ComponentKind::AlphaMask ||
           kind == ComponentKind::GrayscaleMask;
}

brush::BrushResource makeDotResource(const QString& name, bool colour) {
    brush::BrushResource resource;
    resource.name = name.toStdString();
    resource.kind = colour ? brush::ResourceKind::Rgba8 : brush::ResourceKind::Grayscale8;
    resource.width = 32;
    resource.height = 32;
    std::vector<std::uint8_t> pixels(resource.expectedBytes());
    const double centre = 15.5;
    const double radius = 15.5;
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            const double distance = std::hypot(double(x) - centre, double(y) - centre);
            const double coverage = std::clamp(1.0 - distance / radius, 0.0, 1.0);
            const auto index = std::size_t(y) * 32u + std::size_t(x);
            pixels[colour ? index * 4 + 3 : index] =
                static_cast<std::uint8_t>(std::lround(coverage * 255.0));
        }
    }
    resource.setPixels(std::move(pixels));
    return resource;
}

} // namespace

bool BrushStudioModel::canImportTipImage() const {
    if (m_selectedIndex < 0 || std::size_t(m_selectedIndex) >= m_document.components.size()) return false;
    const auto kind = m_document.components[std::size_t(m_selectedIndex)].kind;
    return kind == ComponentKind::Tip || isColourStamp(kind) || isMaskSource(kind);
}

bool BrushStudioModel::importTipImage(const QUrl& url) try {
    if (!canImportTipImage()) return fail(tr("Select a Bitmap Tip or an Image component first."));
    QString accessError;
    const QString path = platform::FileAccess::materializeForRead(
        url.toString(QUrl::FullyEncoded), &accessError);
    if (path.isEmpty()) return fail(accessError);
    const QString displayName = platform::FileAccess::displayName(url.toString(QUrl::FullyEncoded));
    const auto index = std::size_t(m_selectedIndex);
    const bool colour = isColourStamp(m_document.components[index].kind);
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const auto size = reader.size();
    if (!size.isValid() || size.isEmpty()) return fail(tr("Could not read image size: %1").arg(reader.errorString()));
    // Allow space for the decoder, 8-bit conversion and immutable resource.
    // The decoder can still fail explicitly on this system; never downsample.
    const auto pixels = std::uint64_t(size.width()) * std::uint64_t(size.height());
    if (pixels > std::numeric_limits<std::size_t>::max() / 16 ||
        !systemMemoryAvailable(static_cast<std::size_t>(pixels) * 16))
        return fail(tr("Not enough memory to import the full-size tip image."));
    auto image = reader.read();
    if (image.isNull()) return fail(tr("Could not read the tip image: %1").arg(reader.errorString()));
    // Tip: coverage from alpha, or luminance for an opaque image.
    // Image / Colour Image: keep the original colour and coverage.
    const bool rgba = colour || image.hasAlphaChannel();
    image = std::move(image).convertToFormat(rgba ? QImage::Format_RGBA8888 : QImage::Format_Grayscale8);
    if (image.isNull()) return fail(tr("Not enough memory to convert the tip image."));
    brush::BrushResource resource;
    resource.name = QFileInfo(displayName).fileName().toStdString();
    resource.kind = rgba ? brush::ResourceKind::Rgba8 : brush::ResourceKind::Grayscale8;
    resource.width = image.width();
    resource.height = image.height();
    const auto bytes = resource.expectedBytes();
    if (!bytes || bytes > std::numeric_limits<std::uint32_t>::max())
        return fail(tr("The tip image does not fit the .kb v1 pixel representation."));
    std::vector<std::uint8_t> buffer(bytes);
    const auto stride = bytes / std::size_t(resource.height);
    for (int row = 0; row < resource.height; ++row)
        std::memcpy(buffer.data() + std::size_t(row) * stride, image.constScanLine(row), stride);
    resource.setPixels(std::move(buffer));
    const auto componentId = m_document.components[index].id;
    const auto original = resource;
    const bool imported = edit("Import tip image", [&] {
        auto& component = m_document.components[index];
        const auto oldResource = component.resourceId;
        resource.id = m_document.allocateId("r");
        component.resourceId = resource.id;
        if (!m_document.addResource(resource)) return false;
        // Do not rewrite a source shared with another component or an undo step.
        if (!oldResource.empty() && m_document.resourceUsage(oldResource) == 0)
            std::erase_if(m_document.resources, [&](const auto& asset) { return asset.id == oldResource; });
        return true;
    });
    if (imported) m_tipOriginals[componentId] = original;
    return imported;
} catch (const std::bad_alloc&) {
    return fail(tr("Not enough memory to import the tip image."));
} catch (const std::length_error&) {
    return fail(tr("This tip image is too large to import on this system."));
}

bool BrushStudioModel::importTipPng(const QString& base64, const QString& name,
                                      bool addAsNew, const QString& replaceId, bool colourTip) try {
    const auto bytes = QByteArray::fromBase64(base64.toLatin1());
    if (bytes.isEmpty()) return fail(tr("The selected artwork could not be encoded as a tip."));
    const auto image = QImage::fromData(bytes, "PNG");
    if (image.isNull()) return fail(tr("The selected artwork could not be read as a tip."));
    return applyTipImage(image, name, addAsNew, replaceId, colourTip, "Create tip from selection");
} catch (const std::bad_alloc&) {
    return fail(tr("Not enough memory to store the selected tip."));
} catch (const std::length_error&) {
    return fail(tr("This tip is too large for this system."));
}

bool BrushStudioModel::applyTipImage(const QImage& source, const QString& name, bool addAsNew,
                                     const QString& replaceId, bool colourTip, const char* label,
                                     bool rememberOriginal) {
    if (source.isNull() || source.width() <= 0 || source.height() <= 0)
        return fail(tr("The selected artwork is empty."));
    auto converted = source.convertToFormat(QImage::Format_RGBA8888);
    if (converted.isNull()) return fail(tr("Not enough memory to prepare the selected tip."));

    int targetIndex = -1;
    if (addAsNew) {
        targetIndex = -1;
    } else if (!replaceId.isEmpty()) {
        for (int index = 0; index < componentCount(); ++index) {
            if (QString::fromStdString(m_document.components[std::size_t(index)].id) == replaceId) {
                targetIndex = index;
                break;
            }
        }
        if (targetIndex < 0) return fail(tr("That tip is no longer in this brush. Choose another destination."));
    } else {
        targetIndex = m_selectedIndex;
        if (targetIndex < 0) return fail(tr("Select the tip you want to replace first."));
    }

    brush::BrushResource resource;
    resource.name = name.isEmpty() ? "Brush tip" : name.toStdString();
    resource.kind = colourTip ? brush::ResourceKind::Rgba8 : brush::ResourceKind::Grayscale8;
    resource.width = converted.width();
    resource.height = converted.height();
    const auto bytes = resource.expectedBytes();
    if (!bytes || bytes > std::numeric_limits<std::uint32_t>::max())
        return fail(tr("That tip is too large to store in a .kb brush."));
    std::vector<std::uint8_t> buffer(bytes);
    for (int y = 0; y < converted.height(); ++y) {
        const auto* row = converted.constScanLine(y);
        for (int x = 0; x < converted.width(); ++x) {
            const auto* rgba = row + x * 4;
            const auto index = std::size_t(y) * std::size_t(converted.width()) + std::size_t(x);
            if (colourTip) {
                buffer[index * 4] = rgba[0];
                buffer[index * 4 + 1] = rgba[1];
                buffer[index * 4 + 2] = rgba[2];
                buffer[index * 4 + 3] = rgba[3];
            } else {
                // Coverage tips read their value as opacity. A colour selection
                // therefore becomes an alpha outline unless the caller chose the
                // darkness mode, which already wrote luminance into alpha.
                buffer[index] = rgba[3];
            }
        }
    }
    resource.setPixels(std::move(buffer));

    bool applied = false;
    if (addAsNew) {
        applied = edit(label, [&] {
            BrushComponent component;
            component.id = m_document.allocateId("c");
            component.kind = colourTip ? ComponentKind::Image : ComponentKind::Tip;
            component.name = name.isEmpty() ? tr("Brush tip").toStdString() : name.toStdString();
            resource.id = m_document.allocateId("r");
            component.resourceId = resource.id;
            if (!m_document.addResource(resource)) return false;
            m_document.addComponent(std::move(component));
            m_selectedIndex = componentCount() - 1;
            if (rememberOriginal) m_tipOriginals[m_document.components.back().id] = resource;
            return true;
        });
    } else {
        applied = edit(label, [&] {
            auto& target = m_document.components[std::size_t(targetIndex)];
            if (target.kind == ComponentKind::ProceduralShape) {
                target.kind = colourTip ? ComponentKind::Image : ComponentKind::Tip;
                target.parameters.erase("tip-shape");
            } else if (colourTip && target.kind == ComponentKind::Tip) {
                target.kind = ComponentKind::Image;
            } else if (!colourTip) {
                target.kind = ComponentKind::Tip;
            }
            const auto oldResource = target.resourceId;
            resource.id = m_document.allocateId("r");
            target.resourceId = resource.id;
            if (!m_document.addResource(resource)) return false;
            if (!oldResource.empty() && m_document.resourceUsage(oldResource) == 0)
                std::erase_if(m_document.resources, [&](const auto& asset) { return asset.id == oldResource; });
            if (rememberOriginal) m_tipOriginals[target.id] = resource;
            return true;
        });
    }
    return applied;
}

bool BrushStudioModel::newDraftFromTipPng(const QString& base64, const QString& name, bool colourTip) {
    if (!newDraft()) return false;
    if (m_document.components.empty()) return fail(tr("The new brush has no tip to replace."));
    const auto id = QString::fromStdString(m_document.components.front().id);
    if (!importTipPng(base64, name, false, id, colourTip)) return false;
    if (!name.trimmed().isEmpty()) setName(name);
    return true;
}

QVariantList BrushStudioModel::tipComponents() const {
    QVariantList list;
    for (int index = 0; index < componentCount(); ++index) {
        const auto& component = m_document.components[std::size_t(index)];
        if (!isColourStamp(component.kind) && component.kind != ComponentKind::Tip) continue;
        const auto* resource = m_document.resource(component.resourceId);
        list.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(component.id)},
                                {QStringLiteral("name"), QString::fromStdString(component.name)},
                                {QStringLiteral("colour"), isColourStamp(component.kind)},
                                {QStringLiteral("width"), resource ? resource->width : 0},
                                {QStringLiteral("height"), resource ? resource->height : 0}});
    }
    return list;
}

bool BrushStudioModel::canResetTipToOriginal() const {
    const auto* component = selectedComponentData();
    return component && m_tipOriginals.contains(component->id);
}

QString BrushStudioModel::stashedDraftName() const {
    return m_stashed ? m_stashed->name : QString();
}

bool BrushStudioModel::stashCurrentDraft() {
    if (m_stashed) {
        // Preserve the oldest distinct draft, but never let a second unsaved
        // draft disappear behind it.
        return m_modified
            ? fail(tr("A previous unsaved brush is already kept. Restore or save it before starting another."))
            : true;
    }
    if (!m_modified) return true;
    try {
        m_stashed = StashedDraft{m_document, name(), true};
    } catch (const std::bad_alloc&) {
        return fail(tr("Not enough memory to keep the previous brush draft."));
    }
    emit stashChanged();
    return true;
}

bool BrushStudioModel::restoreStashedDraft() {
    if (!m_stashed) return fail(tr("There is no previous brush draft to restore."));
    brush::BrushDocument document = m_stashed->document;
    m_stashed.reset();
    const bool restored = replaceDocument(std::move(document), EditMode::Replace, "Restore previous brush");
    if (restored) {
        m_modified = true;
        emit documentChanged();
    }
    emit stashChanged();
    return restored;
}

QImage BrushStudioModel::selectedTipImage(bool* colour) const {
    const auto* component = selectedComponentData();
    const auto* resource = selectedResource();
    if (colour) *colour = component && isColourStamp(component->kind);
    if (!component || !resource || resource->width <= 0 || resource->height <= 0 ||
        resource->pixels().empty()) return {};
    QImage image(resource->width, resource->height, QImage::Format_RGBA8888);
    if (image.isNull()) return {};
    const auto& pixels = resource->pixels();
    const bool isColour = isColourStamp(component->kind);
    for (int y = 0; y < resource->height; ++y) {
        auto* row = image.scanLine(y);
        for (int x = 0; x < resource->width; ++x) {
            const auto index = std::size_t(y) * std::size_t(resource->width) + std::size_t(x);
            auto* rgba = row + x * 4;
            if (resource->kind == brush::ResourceKind::Grayscale8 ||
                resource->kind == brush::ResourceKind::Alpha8) {
                const auto coverage = index < pixels.size() ? pixels[index] : 0U;
                rgba[0] = rgba[1] = rgba[2] = 255;
                rgba[3] = coverage;
            } else {
                if (index * 4 + 3 >= pixels.size()) continue;
                rgba[0] = pixels[index * 4];
                rgba[1] = pixels[index * 4 + 1];
                rgba[2] = pixels[index * 4 + 2];
                rgba[3] = pixels[index * 4 + 3];
                if (!isColour) {
                    // Colour is discarded for a coverage tip, but transparency
                    // is the coverage artists authored.
                    rgba[3] = pixels[index * 4 + 3];
                }
            }
        }
    }
    return image;
}

bool BrushStudioModel::editTip(const QString& operation, double amount) {
    bool colour = false;
    auto image = selectedTipImage(&colour);
    if (image.isNull()) return fail(tr("Select a bitmap tip with stored pixels first."));
    const auto* component = selectedComponentData();
    const auto* resource = selectedResource();
    if (!component || !resource) return fail(tr("Select a bitmap tip with stored pixels first."));
    if (!m_tipOriginals.contains(component->id)) m_tipOriginals[component->id] = *resource;

    auto clamp8 = [](double value) { return std::uint8_t(std::clamp(std::lround(value), 0L, 255L)); };
    if (operation == QStringLiteral("flip-horizontal")) {
        image = image.mirrored(true, false);
    } else if (operation == QStringLiteral("flip-vertical")) {
        image = image.mirrored(false, true);
    } else if (operation == QStringLiteral("rotate-left")) {
        image = image.transformed(QTransform().rotate(-90));
    } else if (operation == QStringLiteral("rotate-right")) {
        image = image.transformed(QTransform().rotate(90));
    } else if (operation == QStringLiteral("crop")) {
        int left = image.width(), top = image.height(), right = -1, bottom = -1;
        for (int y = 0; y < image.height(); ++y) {
            const auto* row = image.constScanLine(y);
            for (int x = 0; x < image.width(); ++x) {
                if (row[x * 4 + 3] == 0) continue;
                left = std::min(left, x);
                top = std::min(top, y);
                right = std::max(right, x);
                bottom = std::max(bottom, y);
            }
        }
        if (right < left || bottom < top) return fail(tr("This tip is fully transparent, so there is nothing to crop to."));
        image = image.copy(left, top, right - left + 1, bottom - top + 1);
    } else if (operation == QStringLiteral("invert")) {
        for (int y = 0; y < image.height(); ++y) {
            auto* row = image.scanLine(y);
            for (int x = 0; x < image.width(); ++x) {
                auto* rgba = row + x * 4;
                if (colour) {
                    rgba[0] = 255 - rgba[0];
                    rgba[1] = 255 - rgba[1];
                    rgba[2] = 255 - rgba[2];
                } else {
                    rgba[3] = 255 - rgba[3];
                }
            }
        }
    } else if (operation == QStringLiteral("contrast")) {
        const double factor = 1.0 + std::clamp(amount, -100.0, 200.0) / 100.0;
        for (int y = 0; y < image.height(); ++y) {
            auto* row = image.scanLine(y);
            for (int x = 0; x < image.width(); ++x) {
                auto* rgba = row + x * 4;
                if (colour) {
                    for (int c = 0; c < 3; ++c)
                        rgba[c] = clamp8((rgba[c] - 128.0) * factor + 128.0);
                } else {
                    rgba[3] = clamp8((rgba[3] - 128.0) * factor + 128.0);
                }
            }
        }
    } else if (operation == QStringLiteral("transparency")) {
        const double factor = 1.0 - std::clamp(amount, 0.0, 100.0) / 100.0;
        for (int y = 0; y < image.height(); ++y) {
            auto* row = image.scanLine(y);
            for (int x = 0; x < image.width(); ++x)
                row[x * 4 + 3] = clamp8(row[x * 4 + 3] * factor);
        }
    } else if (operation == QStringLiteral("grayscale")) {
        for (int y = 0; y < image.height(); ++y) {
            auto* row = image.scanLine(y);
            for (int x = 0; x < image.width(); ++x) {
                auto* rgba = row + x * 4;
                const auto luminance = clamp8(0.2126 * rgba[0] + 0.7152 * rgba[1] + 0.0722 * rgba[2]);
                rgba[0] = rgba[1] = rgba[2] = luminance;
            }
        }
    } else if (operation == QStringLiteral("alpha")) {
        // Extract a coverage outline. If the artwork is fully opaque, its
        // darkness becomes the outline rather than producing an empty tip.
        bool opaque = true;
        for (int y = 0; y < image.height(); ++y) {
            const auto* row = image.constScanLine(y);
            for (int x = 0; x < image.width(); ++x)
                if (row[x * 4 + 3] != 255) { opaque = false; break; }
        }
        for (int y = 0; y < image.height(); ++y) {
            auto* row = image.scanLine(y);
            for (int x = 0; x < image.width(); ++x) {
                auto* rgba = row + x * 4;
                const auto coverage = opaque
                    ? clamp8(255.0 - (0.2126 * rgba[0] + 0.7152 * rgba[1] + 0.0722 * rgba[2]))
                    : rgba[3];
                rgba[0] = rgba[1] = rgba[2] = 255;
                rgba[3] = coverage;
            }
        }
    } else {
        return fail(tr("That tip edit is not available."));
    }
    if (image.isNull() || image.width() <= 0 || image.height() <= 0)
        return fail(tr("That tip edit produced no usable image."));
    return applyTipImage(image, QString::fromStdString(component->name), false,
                         QString::fromStdString(component->id), colour, "Edit tip", false);
}

bool BrushStudioModel::resizeTip(int width, int height) {
    if (width <= 0 || height <= 0) return fail(tr("Enter a tip width and height greater than zero."));
    bool colour = false;
    auto image = selectedTipImage(&colour);
    if (image.isNull()) return fail(tr("Select a bitmap tip with stored pixels first."));
    const auto* component = selectedComponentData();
    if (!component) return fail(tr("Select a bitmap tip with stored pixels first."));
    if (std::uint64_t(width) * std::uint64_t(height) > std::numeric_limits<std::size_t>::max() / 8 ||
        !systemMemoryAvailable(std::size_t(width) * std::size_t(height) * 8))
        return fail(tr("There is not enough memory for a tip that size."));
    const auto scaled = image.scaled(width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (scaled.isNull()) return fail(tr("The tip could not be resized to that size."));
    return applyTipImage(scaled, QString::fromStdString(component->name), false,
                         QString::fromStdString(component->id), colour, "Resize tip", false);
}

bool BrushStudioModel::resetTipToOriginal() {
    const auto* component = selectedComponentData();
    if (!component || !m_tipOriginals.contains(component->id))
        return fail(tr("This tip has no imported original to return to."));
    const auto& original = m_tipOriginals[component->id];
    const bool colour = isColourStamp(component->kind);
    // Build an image from the stored resource without going through the live
    // pixels, which may be a later revision.
    QImage image(original.width, original.height, QImage::Format_RGBA8888);
    if (image.isNull()) return fail(tr("There is not enough memory to restore this tip."));
    for (int y = 0; y < original.height; ++y) {
        auto* row = image.scanLine(y);
        for (int x = 0; x < original.width; ++x) {
            const auto index = std::size_t(y) * std::size_t(original.width) + std::size_t(x);
            auto* rgba = row + x * 4;
            if (original.kind == brush::ResourceKind::Grayscale8 ||
                original.kind == brush::ResourceKind::Alpha8) {
                rgba[0] = rgba[1] = rgba[2] = 255;
                rgba[3] = index < original.pixels().size() ? original.pixels()[index] : 0U;
            } else if (index * 4 + 3 < original.pixels().size()) {
                rgba[0] = original.pixels()[index * 4];
                rgba[1] = original.pixels()[index * 4 + 1];
                rgba[2] = original.pixels()[index * 4 + 2];
                rgba[3] = original.pixels()[index * 4 + 3];
            }
        }
    }
    return applyTipImage(image, QString::fromStdString(component->name), false,
                         QString::fromStdString(component->id), colour,
                         "Reset tip to imported artwork", false);
}

QVariantMap BrushStudioModel::loadSelectedPixels() const {
    const auto* resource = selectedResource();
    if (!resource || resource->pixels().empty() || resource->width <= 0 || resource->height <= 0) return {};
    const auto count = std::size_t(resource->width) * std::size_t(resource->height);
    QVariantList rgba;
    rgba.reserve(qsizetype(count));
    const auto& pixels = resource->pixels();
    for (std::size_t i = 0; i < count; ++i) {
        std::uint32_t r = 255, g = 255, b = 255, a = 255;
        if (resource->kind == brush::ResourceKind::Grayscale8) {
            a = pixels[i];
        } else {
            r = pixels[i * 4];
            g = pixels[i * 4 + 1];
            b = pixels[i * 4 + 2];
            a = pixels[i * 4 + 3];
        }
        rgba.append((a << 24) | (r << 16) | (g << 8) | b);
    }
    return QVariantMap{{QStringLiteral("width"), resource->width},
                       {QStringLiteral("height"), resource->height},
                       {QStringLiteral("rgba"), rgba}};
}

bool BrushStudioModel::setTipPixels(const QVariantList& rgba, int width, int height) try {
    if (m_selectedIndex < 0 || std::size_t(m_selectedIndex) >= m_document.components.size())
        return fail(tr("Select a tip, image or mask component before painting its pixels."));
    if (width <= 0 || height <= 0 || rgba.size() != qsizetype(width) * qsizetype(height))
        return fail(tr("The painted tip has an invalid size."));
    const auto& component = m_document.components[std::size_t(m_selectedIndex)];
    const bool colour = isColourStamp(component.kind) && !isMaskSource(component.kind);
    brush::BrushResource resource;
    resource.name = "Painted tip";
    resource.kind = colour ? brush::ResourceKind::Rgba8 : brush::ResourceKind::Grayscale8;
    resource.width = width;
    resource.height = height;
    const auto bytes = resource.expectedBytes();
    if (!bytes || bytes > std::numeric_limits<std::uint32_t>::max())
        return fail(tr("The painted tip does not fit the .kb pixel representation."));
    if (std::uint64_t(width) * std::uint64_t(height) > std::numeric_limits<std::size_t>::max() / 16 ||
        !systemMemoryAvailable(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 16))
        return fail(tr("Not enough memory for the painted tip."));
    std::vector<std::uint8_t> buffer(bytes);
    bool hasAlpha = false;
    for (const auto& value : rgba) {
        bool ok = false;
        const auto packed = value.toUInt(&ok);
        if (!ok) return fail(tr("The painted tip contains an invalid pixel."));
        hasAlpha = hasAlpha || ((packed >> 24) & 255U) != 255U;
    }
    for (qsizetype i = 0; i < rgba.size(); ++i) {
        bool ok = false;
        const auto packed = rgba.at(i).toUInt(&ok);
        const auto r = (packed >> 16) & 255U;
        const auto g = (packed >> 8) & 255U;
        const auto b = packed & 255U;
        const auto a = (packed >> 24) & 255U;
        if (colour) {
            const auto offset = std::size_t(i) * 4u;
            buffer[offset] = static_cast<std::uint8_t>(r);
            buffer[offset + 1] = static_cast<std::uint8_t>(g);
            buffer[offset + 2] = static_cast<std::uint8_t>(b);
            buffer[offset + 3] = static_cast<std::uint8_t>(a);
        } else {
            // A painted coverage mask can be transparent-on-black or a grey
            // canvas. Alpha wins when present; otherwise luminance is the
            // coverage the artist sees.
            const auto luminance = static_cast<unsigned>(std::lround(0.2126 * r + 0.7152 * g + 0.0722 * b));
            buffer[std::size_t(i)] = static_cast<std::uint8_t>(hasAlpha ? a : std::min(255U, luminance));
        }
    }
    resource.setPixels(std::move(buffer));
    const auto componentId = m_document.components[std::size_t(m_selectedIndex)].id;
    const auto original = resource;
    const bool painted = edit("Paint tip", [&] {
        auto& selected = m_document.components[std::size_t(m_selectedIndex)];
        const auto oldResource = selected.resourceId;
        resource.id = m_document.allocateId("r");
        selected.resourceId = resource.id;
        if (!m_document.addResource(resource)) return false;
        if (!oldResource.empty() && m_document.resourceUsage(oldResource) == 0)
            std::erase_if(m_document.resources, [&](const auto& asset) { return asset.id == oldResource; });
        return true;
    });
    if (painted && !m_tipOriginals.contains(componentId)) m_tipOriginals[componentId] = original;
    return painted;
} catch (const std::bad_alloc&) {
    return fail(tr("Not enough memory to store the painted tip."));
} catch (const std::length_error&) {
    return fail(tr("This painted tip is too large for this system."));
}

QString BrushStudioModel::addComponent(int kind) {
    if (kind < 0 || kind >= int(std::size(kComponentKinds))) {
        fail(QStringLiteral("That component kind is not valid."));
        return {};
    }
    const ComponentKind componentKind = kComponentKinds[kind];
    QString id;
    const bool added = edit("Add component", [this, componentKind, &id] {
        BrushComponent component;
        component.id = m_document.allocateId("c");
        component.kind = componentKind;
        component.name = componentKindLabel(componentKind).toStdString();
        if (componentKind == ComponentKind::ProceduralShape) {
            component.parameters.set("tip-shape", 0.0);
        }
        if (kindNeedsPixels(componentKind)) {
            brush::BrushResource resource = makeDotResource(QStringLiteral("Dot"), isColourStamp(componentKind));
            resource.id = m_document.allocateId("r");
            component.resourceId = resource.id;
            if (!m_document.addResource(std::move(resource))) return false;
        }
        id = QString::fromStdString(component.id);
        if (!m_document.addComponent(std::move(component))) return false;
        m_selectedIndex = int(m_document.components.size()) - 1;
        return true;
    });
    return added ? id : QString{};
}

QString BrushStudioModel::duplicateComponent(const QString& id) {
    QString created;
    const std::string source = id.toStdString();
    if (!m_document.component(source)) {
        fail(QStringLiteral("There is no component with that id."));
        return QString();
    }
    const bool duplicated = edit("Duplicate component", [this, &source, &created] {
        std::string newId;
        if (!m_document.duplicateComponent(source, &newId)) return false;
        m_selectedIndex = m_document.componentIndex(newId);
        created = QString::fromStdString(newId);
        return true;
    });
    return duplicated ? created : QString{};
}

bool BrushStudioModel::removeComponent(const QString& id) {
    const std::string target = id.toStdString();
    if (!m_document.component(target)) {
        fail(QStringLiteral("There is no component with that id."));
        return false;
    }
    return edit("Delete component", [this, &target] {
        if (!m_document.removeComponent(target)) return false;
        if (m_selectedIndex >= int(m_document.components.size())) {
            m_selectedIndex = int(m_document.components.size()) - 1;
        }
        return true;
    });
}

bool BrushStudioModel::moveComponent(const QString& id, int newIndex) {
    const std::string target = id.toStdString();
    if (!m_document.component(target)) {
        fail(QStringLiteral("There is no component with that id."));
        return false;
    }
    if (newIndex < 0 || static_cast<std::size_t>(newIndex) >= m_document.components.size()) {
        return fail(QStringLiteral("That component position is outside the list."));
    }
    return edit("Reorder components", [this, &target, newIndex] {
        if (!m_document.moveComponent(target, newIndex)) return false;
        m_selectedIndex = newIndex;
        return true;
    });
}

BrushComponent* BrushStudioModel::editableComponent(const QString& id) {
    auto* component = m_document.component(id.toStdString());
    if (!component) fail(QStringLiteral("There is no component with that id."));
    return component;
}

bool BrushStudioModel::setComponentName(const QString& id, const QString& value) try {
    auto* component = editableComponent(id);
    if (!component) return false;
    if (value.trimmed().isEmpty()) return fail(QStringLiteral("A component needs a name."));
    return changeSetting("Rename component", component->name, value.toStdString());
} catch (const std::bad_alloc&) { return historyMemoryError(); }

bool BrushStudioModel::setComponentVisible(const QString& id, bool visible) {
    auto* component = editableComponent(id);
    return component && changeSetting("Toggle component", component->visible, visible);
}

bool BrushStudioModel::setComponentOpacity(const QString& id, double opacity) {
    auto* component = editableComponent(id);
    if (!component) return false;
    if (!std::isfinite(opacity) || opacity < 0.0 || opacity > 1.0) {
        return fail(QStringLiteral("Component opacity must be between 0 and 1."));
    }
    return changeSetting("Component opacity", component->opacity, opacity);
}

bool BrushStudioModel::setComponentBlend(const QString& id, int blend) {
    auto* component = editableComponent(id);
    if (!component) return false;
    if (blend < 0 || blend > int(ComponentBlend::Mask)) {
        return fail(QStringLiteral("That component blend mode is not valid."));
    }
    return changeSetting("Component blend", component->blend, static_cast<ComponentBlend>(blend));
}

bool BrushStudioModel::setComponentErases(const QString& id, bool erases) {
    auto* component = editableComponent(id);
    return component && changeSetting("Component eraser", component->erases, erases);
}

bool BrushStudioModel::setComponentTransform(const QString& id, const QString& key, double value) {
    auto* component = editableComponent(id);
    if (!component) return false;
    for (const auto& setting : kTransformSettings) {
        if (key != QLatin1String(setting.key)) continue;
        const auto& info = *brush::findParameter(setting.parameter);
        const double low = info.minimum / setting.units;
        const double high = info.maximum / setting.units;
        if (!std::isfinite(value) || value < low || value > high) {
            return fail(QStringLiteral("Component %1 must be between %2 and %3.")
                        .arg(key).arg(low).arg(high));
        }
        return changeSetting("Component transform", component->transform.*setting.field, value);
    }
    return fail(QStringLiteral("There is no component transform called '%1'.").arg(key));
}

bool BrushStudioModel::setComponentWeight(const QString& id, double weight) {
    auto* component = editableComponent(id);
    if (!component) return false;
    const auto& info = *brush::findParameter("component-weight");
    if (!brush::parameterInRange(info, weight)) {
        return fail(QStringLiteral("Component weight must be between %1 and %2.")
                    .arg(info.minimum).arg(info.maximum));
    }
    if (const auto* group = m_document.group(component->groupId);
        weight == 0.0 && group && group->mode == SelectionMode::Weighted &&
        !hasPositiveWeight(m_document, *group, component->id)) {
        return fail(QStringLiteral("A weighted group needs at least one member with a positive weight."));
    }
    return changeSetting("Component weight", component->weight, weight);
}

bool BrushStudioModel::setComponentMask(const QString& id, const QString& maskId) {
    auto* component = editableComponent(id);
    if (!component) return false;
    const std::string mask = maskId.toStdString();
    if (!mask.empty()) {
        if (mask == component->id) return fail(tr("A component cannot use itself as its mask."));
        const auto* source = m_document.component(mask);
        if (!source || !isMaskSource(source->kind))
            return fail(tr("Choose a texture or mask component for this mark."));
        if (source->resourceId.empty() || !m_document.resource(source->resourceId))
            return fail(tr("The chosen texture or mask has no pixels."));
    }
    return changeSetting("Component mask", component->maskComponentId, mask);
}

// ---- texture stack ---------------------------------------------------------

QVariantMap BrushStudioModel::textureLayerRow(int index) const {
    QVariantMap map;
    if (index < 0 || static_cast<std::size_t>(index) >= m_document.textureLayers.size()) return map;
    const auto& layer = m_document.textureLayers[static_cast<std::size_t>(index)];
    const auto* image = m_document.resource(layer.resourceId);
    map.insert(QStringLiteral("id"), QString::fromStdString(layer.id));
    map.insert(QStringLiteral("index"), index);
    map.insert(QStringLiteral("name"), QString::fromStdString(layer.name));
    map.insert(QStringLiteral("resourceId"), QString::fromStdString(layer.resourceId));
    map.insert(QStringLiteral("resourceName"), image ? QString::fromStdString(image->name) : QString{});
    map.insert(QStringLiteral("resourceWidth"), image ? image->width : 0);
    map.insert(QStringLiteral("resourceHeight"), image ? image->height : 0);
    map.insert(QStringLiteral("enabled"), layer.enabled);
    map.insert(QStringLiteral("strength"), layer.strength);
    map.insert(QStringLiteral("scale"), layer.scale);
    map.insert(QStringLiteral("rotation"), layer.rotationDegrees);
    map.insert(QStringLiteral("offsetX"), layer.offsetX);
    map.insert(QStringLiteral("offsetY"), layer.offsetY);
    map.insert(QStringLiteral("contrast"), layer.contrast);
    map.insert(QStringLiteral("invert"), layer.invert);
    map.insert(QStringLiteral("variation"), layer.variation);
    map.insert(QStringLiteral("pressure"), layer.pressureStrength);
    map.insert(QStringLiteral("placement"), int(layer.placement));
    map.insert(QStringLiteral("placementLabel"), texturePlacementLabel(layer.placement));
    map.insert(QStringLiteral("blend"), int(layer.blend));
    map.insert(QStringLiteral("blendLabel"), textureBlendLabel(layer.blend));
    map.insert(QStringLiteral("renders"), textureEditingSupported());
    map.insert(QStringLiteral("hasPixels"), image && !image->pixels().empty());
    return map;
}

QVariantList BrushStudioModel::textureLayers() const {
    QVariantList rows;
    rows.reserve(static_cast<qsizetype>(m_document.textureLayers.size()));
    for (int i = 0; i < static_cast<int>(m_document.textureLayers.size()); ++i)
        rows.push_back(textureLayerRow(i));
    return rows;
}

QString BrushStudioModel::selectedTextureId() const {
    if (m_document.textureLayers.empty()) return {};
    if (m_document.textureLayerIndex(m_selectedTextureId.toStdString()) < 0)
        return QString::fromStdString(m_document.textureLayers.front().id);
    return m_selectedTextureId;
}

QVariantMap BrushStudioModel::selectedTextureLayer() const {
    if (m_document.textureLayers.empty()) return {};
    int index = m_document.textureLayerIndex(m_selectedTextureId.toStdString());
    if (index < 0) index = 0;
    return textureLayerRow(index);
}

QVariantList BrushStudioModel::textureCandidates() const {
    QVariantList rows;
    for (const auto& resource : m_document.resources) {
        if (resource.width <= 0 || resource.height <= 0 || resource.pixels().empty()) continue;
        QVariantMap row;
        row.insert(QStringLiteral("id"), QString::fromStdString(resource.id));
        row.insert(QStringLiteral("name"), QString::fromStdString(resource.name));
        row.insert(QStringLiteral("width"), resource.width);
        row.insert(QStringLiteral("height"), resource.height);
        row.insert(QStringLiteral("format"),
                   QString::fromUtf8(brush::toString(resource.kind)));
        rows.push_back(row);
    }
    return rows;
}

bool BrushStudioModel::selectTextureLayer(const QString& id) {
    if (!id.isEmpty() && !m_document.textureLayer(id.toStdString()))
        return fail(tr("There is no texture layer with that id."));
    if (m_selectedTextureId == id) return true;
    m_selectedTextureId = id;
    emit textureChanged();
    return true;
}

brush::BrushTextureLayer* BrushStudioModel::editableTextureLayer(const QString& id) {
    auto* layer = m_document.textureLayer(id.toStdString());
    if (!layer) fail(tr("Select a texture layer first."));
    return layer;
}

bool BrushStudioModel::addTextureLayer(brush::BrushTextureLayer layer, const char* label) {
    const bool added = edit(label, [this, &layer] {
        layer.id = m_document.allocateId("t");
        if (!m_document.addTextureLayer(layer)) return false;
        m_selectedTextureId = QString::fromStdString(layer.id);
        return true;
    });
    return added;
}

bool BrushStudioModel::addTextureLayerFromResource(const QString& resourceId) try {
    const auto* resource = m_document.resource(resourceId.toStdString());
    if (!resource || resource->pixels().empty())
        return fail(tr("Choose a texture image that is already in this brush."));
    brush::BrushTextureLayer layer;
    layer.name = resource->name.empty() ? tr("Texture").toStdString() : resource->name;
    layer.resourceId = resourceId.toStdString();
    return addTextureLayer(std::move(layer), "Add texture layer");
} catch (const std::bad_alloc&) { return historyMemoryError(); }

bool BrushStudioModel::addBuiltInTexture(const QString& kind) try {
    const auto image = builtInTexture(kind);
    if (image.isNull()) return fail(tr("That starter texture is not available."));
    QString name;
    if (kind == QStringLiteral("paper")) name = tr("Paper grain");
    else if (kind == QStringLiteral("canvas")) name = tr("Canvas weave");
    else if (kind == QStringLiteral("speckle")) name = tr("Dry speckle");
    else if (kind == QStringLiteral("mottle")) name = tr("Soft mottle");
    else return fail(tr("That starter texture is not available."));
    auto resource = textureResourceFromImage(image, name);
    if (resource.pixels().empty())
        return fail(tr("Not enough memory to prepare that texture."));
    if (m_memoryCheck && !m_memoryCheck(m_memoryContext, resource.pixels().size()))
        return fail(tr("Not enough memory to add that texture layer."));
    const bool added = edit("Add built-in texture", [this, &resource, &name] {
        resource.id = m_document.allocateId("r");
        if (!m_document.addResource(resource)) return false;
        brush::BrushTextureLayer layer;
        layer.name = name.toStdString();
        layer.resourceId = resource.id;
        layer.id = m_document.allocateId("t");
        if (!m_document.addTextureLayer(layer)) return false;
        m_selectedTextureId = QString::fromStdString(layer.id);
        return true;
    });
    return added;
} catch (const std::bad_alloc&) { return historyMemoryError(); }
  catch (const std::length_error&) { return fail(tr("That texture is too large to store on this system.")); }

bool BrushStudioModel::importTextureLayer(const QUrl& url) try {
    QString accessError;
    const QString path = platform::FileAccess::materializeForRead(
        url.toString(QUrl::FullyEncoded), &accessError);
    if (path.isEmpty()) return fail(accessError);
    const QString displayName = platform::FileAccess::displayName(url.toString(QUrl::FullyEncoded));
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    if (!size.isValid() || size.isEmpty())
        return fail(tr("Could not read image size: %1").arg(reader.errorString()));
    const auto pixels = std::uint64_t(size.width()) * std::uint64_t(size.height());
    if (pixels > std::numeric_limits<std::size_t>::max() / 16 ||
        (m_memoryCheck && !m_memoryCheck(m_memoryContext, static_cast<std::size_t>(pixels) * 16)))
        return fail(tr("Not enough memory to import the full-size texture. Nothing was changed."));
    const auto image = reader.read();
    if (image.isNull()) return fail(tr("Could not read the texture image: %1").arg(reader.errorString()));
    auto resource = textureResourceFromImage(image, QFileInfo(displayName).completeBaseName());
    if (resource.pixels().empty())
        return fail(tr("Not enough memory to prepare the texture image. Nothing was changed."));
    const auto name = QFileInfo(displayName).completeBaseName();
    const bool added = edit("Import texture layer", [this, &resource, &name] {
        resource.id = m_document.allocateId("r");
        if (!m_document.addResource(resource)) return false;
        brush::BrushTextureLayer layer;
        layer.name = name.toStdString();
        layer.resourceId = resource.id;
        layer.id = m_document.allocateId("t");
        layer.strength = 0.65;
        layer.scale = 1.0;
        layer.blend = ComponentBlend::Multiply;
        if (!m_document.addTextureLayer(layer)) return false;
        m_selectedTextureId = QString::fromStdString(layer.id);
        return true;
    });
    return added;
} catch (const std::bad_alloc&) {
    return fail(tr("Not enough memory to import the texture image. Nothing was changed."));
} catch (const std::length_error&) {
    return fail(tr("This texture image is too large to import on this system."));
}

bool BrushStudioModel::removeTextureLayer(const QString& id) {
    if (!m_document.textureLayer(id.toStdString())) return fail(tr("There is no texture layer with that id."));
    const bool removed = edit("Remove texture layer", [this, &id] {
        if (!m_document.removeTextureLayer(id.toStdString())) return false;
        if (m_selectedTextureId == id)
            m_selectedTextureId = m_document.textureLayers.empty() ? QString{}
                : QString::fromStdString(m_document.textureLayers.front().id);
        return true;
    });
    return removed;
}

bool BrushStudioModel::moveTextureLayer(const QString& id, int newIndex) {
    if (!m_document.textureLayer(id.toStdString())) return fail(tr("There is no texture layer with that id."));
    if (newIndex < 0 || newIndex >= static_cast<int>(m_document.textureLayers.size()))
        return fail(tr("That texture layer position is outside the list."));
    const bool moved = edit("Reorder texture layers", [this, &id, newIndex] {
        return m_document.moveTextureLayer(id.toStdString(), newIndex);
    });
    return moved;
}

bool BrushStudioModel::setTextureLayerName(const QString& id, const QString& name) {
    auto* layer = editableTextureLayer(id);
    if (!layer) return false;
    if (name.trimmed().isEmpty()) return fail(tr("A texture layer needs a name."));
    return changeSetting("Rename texture layer", layer->name, name.toStdString());
}

bool BrushStudioModel::setTextureLayerEnabled(const QString& id, bool enabled) {
    auto* layer = editableTextureLayer(id);
    return layer && changeSetting("Toggle texture layer", layer->enabled, enabled);
}

bool BrushStudioModel::setTextureLayerResource(const QString& id, const QString& resourceId) {
    auto* layer = editableTextureLayer(id);
    if (!layer) return false;
    const auto* resource = m_document.resource(resourceId.toStdString());
    if (!resource || resource->pixels().empty())
        return fail(tr("Choose a texture image that is already in this brush."));
    return changeSetting("Texture image", layer->resourceId, resourceId.toStdString());
}

bool BrushStudioModel::setTextureLayerSetting(const QString& id, const QString& key, double value) {
    auto* layer = editableTextureLayer(id);
    if (!layer || !std::isfinite(value)) return layer != nullptr;
    const bool valid =
        (key == QStringLiteral("strength") && value >= 0.0 && value <= 1.0) ||
        (key == QStringLiteral("scale") && value >= 0.05 && value <= 20.0) ||
        (key == QStringLiteral("rotation") && value >= -180.0 && value <= 180.0) ||
        (key == QStringLiteral("offsetX") && value >= -2.0 && value <= 2.0) ||
        (key == QStringLiteral("offsetY") && value >= -2.0 && value <= 2.0) ||
        (key == QStringLiteral("contrast") && value >= 0.0 && value <= 2.0) ||
        (key == QStringLiteral("variation") && value >= 0.0 && value <= 1.0);
    if (!valid) return fail(tr("That texture value is outside the supported range."));
    bool changed = false;
    if (key == QStringLiteral("strength")) changed = changeSetting("Texture strength", layer->strength, value);
    else if (key == QStringLiteral("scale")) changed = changeSetting("Texture scale", layer->scale, value);
    else if (key == QStringLiteral("rotation")) changed = changeSetting("Texture rotation", layer->rotationDegrees, value);
    else if (key == QStringLiteral("offsetX")) changed = changeSetting("Texture position", layer->offsetX, value);
    else if (key == QStringLiteral("offsetY")) changed = changeSetting("Texture position", layer->offsetY, value);
    else if (key == QStringLiteral("contrast")) changed = changeSetting("Texture contrast", layer->contrast, value);
    else if (key == QStringLiteral("variation")) changed = changeSetting("Texture variation", layer->variation, value);
    return changed;
}

bool BrushStudioModel::setTextureLayerInvert(const QString& id, bool invert) {
    auto* layer = editableTextureLayer(id);
    return layer && changeSetting("Invert texture", layer->invert, invert);
}

bool BrushStudioModel::setTextureLayerPressure(const QString& id, bool enabled) {
    auto* layer = editableTextureLayer(id);
    return layer && changeSetting("Pressure grain", layer->pressureStrength, enabled);
}

bool BrushStudioModel::setTextureLayerPlacement(const QString& id, int placement) {
    auto* layer = editableTextureLayer(id);
    if (!layer) return false;
    if (placement < 0 || placement > 2) return fail(tr("That texture placement is not available."));
    return changeSetting("Texture placement", layer->placement,
                         static_cast<brush::TexturePlacement>(placement));
}

bool BrushStudioModel::setTextureLayerBlend(const QString& id, int blend) {
    auto* layer = editableTextureLayer(id);
    if (!layer) return false;
    if (blend < int(ComponentBlend::Normal) || blend > int(ComponentBlend::Overlay))
        return fail(tr("That texture blending mode is not available."));
    return changeSetting("Texture blending", layer->blend,
                         static_cast<ComponentBlend>(blend));
}

QString BrushStudioModel::createGroup(const QString& name) {
    return createGroupInParent(name, {});
}

QString BrushStudioModel::createGroupInParent(const QString& name, const QString& parentId) {
    if (!parentId.isEmpty() && !m_document.group(parentId.toStdString())) {
        fail(tr("There is no parent group with that id."));
        return {};
    }
    QString id;
    const bool added = edit("Add group", [this, &name, &parentId, &id] {
        brush::ComponentGroup group;
        group.id = m_document.allocateId("g");
        group.name = name.isEmpty() ? "Group " + group.id : name.toStdString();
        group.mode = SelectionMode::All;
        group.parentGroupId = parentId.toStdString();
        id = QString::fromStdString(group.id);
        return m_document.addGroup(std::move(group));
    });
    return added ? id : QString{};
}

bool BrushStudioModel::setGroupName(const QString& groupId, const QString& name) {
    auto* group = m_document.group(groupId.toStdString());
    if (!group) return fail(tr("There is no group with that id."));
    if (name.trimmed().isEmpty()) return fail(tr("A group needs a name."));
    return changeSetting("Rename group", group->name, name.toStdString());
}

bool BrushStudioModel::setGroupParent(const QString& groupId, const QString& parentId) {
    auto* group = m_document.group(groupId.toStdString());
    if (!group) return fail(tr("There is no group with that id."));
    const std::string parent = parentId.toStdString();
    if (!parent.empty()) {
        if (!m_document.group(parent)) return fail(tr("There is no parent group with that id."));
        for (const brush::ComponentGroup* cursor = m_document.group(parent); cursor;
             cursor = cursor->parentGroupId.empty() ? nullptr : m_document.group(cursor->parentGroupId)) {
            if (cursor->id == group->id) return fail(tr("A group cannot be placed inside itself."));
        }
    }
    return changeSetting("Group parent", group->parentGroupId, parent);
}

bool BrushStudioModel::assignToGroup(const QString& componentId, const QString& groupId) {
    const std::string id = componentId.toStdString();
    const std::string destination = groupId.toStdString();
    const BrushComponent* component = m_document.component(id);
    if (!component) {
        fail(QStringLiteral("There is no component with that id."));
        return false;
    }
    if (!destination.empty() && !m_document.group(destination)) {
        fail(QStringLiteral("There is no group with that id."));
        return false;
    }
    if (component->groupId == destination) return false;
    return edit("Move component to group", [&] { return m_document.setComponentGroup(id, destination); });
}

bool BrushStudioModel::setGroupMode(const QString& groupId, int mode) {
    auto* group = m_document.group(groupId.toStdString());
    if (!group) return fail(QStringLiteral("There is no group with that id."));
    if (mode < 0 || mode > int(SelectionMode::Combination)) {
        return fail(QStringLiteral("That group selection mode is not valid."));
    }
    const auto value = static_cast<SelectionMode>(mode);
    if (value == SelectionMode::Weighted && !group->members.empty() &&
        !hasPositiveWeight(m_document, *group)) {
        return fail(QStringLiteral("A weighted group needs at least one member with a positive weight."));
    }
    return changeSetting("Group selection mode", group->mode, value);
}

bool BrushStudioModel::setGroupMembersPerStamp(const QString& groupId, int count) {
    auto* group = m_document.group(groupId.toStdString());
    if (!group) return fail(QStringLiteral("There is no group with that id."));
    if (count < 1) return fail(QStringLiteral("Members per stamp must be at least one."));
    return changeSetting("Members per stamp", group->membersPerStamp, count);
}

bool BrushStudioModel::removeGroup(const QString& groupId) {
    const std::string id = groupId.toStdString();
    if (!m_document.group(id)) {
        fail(QStringLiteral("There is no group with that id."));
        return false;
    }
    if (m_document.groupHasGenerator(id)) {
        fail(QStringLiteral("Move or remove this group's generators before deleting it."));
        return false;
    }
    return edit("Delete group", [&] { return m_document.removeGroup(id); });
}

// ---- settings ---------------------------------------------------------------

namespace {

QVariantMap parameterPresentation(const brush::ParameterInfo& info) {
    const QString key = QString::fromUtf8(info.name);
    QVariantMap map{
        {QStringLiteral("key"), key},
        {QStringLiteral("label"), QString::fromUtf8(info.label)},
        {QStringLiteral("description"), QString::fromUtf8(info.description)},
        {QStringLiteral("section"), QString::fromUtf8(brush::parameterSection(info.name))},
        {QStringLiteral("scope"), int(info.scope)},
        {QStringLiteral("unit"), unitName(info.unit)},
        {QStringLiteral("min"), info.minimum},
        {QStringLiteral("max"), info.maximum},
        {QStringLiteral("default"), info.defaultValue},
    };
    if (key == QStringLiteral("tip-shape")) {
        // Existing procedural tip choices; the numeric storage values are
        // documented by the registry and validated in setParameterValue().
        map.insert(QStringLiteral("editor"), QStringLiteral("choice"));
        map.insert(QStringLiteral("choices"), QStringList{BrushStudioModel::tr("Round"), BrushStudioModel::tr("Textured"),
            BrushStudioModel::tr("Bristle"), BrushStudioModel::tr("Graphite"), BrushStudioModel::tr("Stipple")});
    } else {
        // Very wide domains (such as size) use precision entry, not a rail
        // where the usual values would all be at the very first pixel.
        map.insert(QStringLiteral("editor"), info.maximum - info.minimum > 10000
                   ? QStringLiteral("number") : QStringLiteral("slider"));
    }
    return map;
}

bool parameterApplies(const brush::ParameterInfo& info, const BrushComponent* selected) {
    if (info.scope == brush::ParameterScope::Brush) return true;
    if (!selected) return false;
    const std::string_view key(info.name);
    if (key == "tip-shape") return selected->kind == ComponentKind::ProceduralShape;
    return key == "component-opacity" || key == "component-weight" ||
        std::ranges::any_of(kTransformSettings, [key](const auto& setting) { return key == setting.parameter; });
}

} // namespace

QVariantList BrushStudioModel::parameters() const {
    QVariantList list;
    for (const auto& info : brush::parameterRegistry()) {
        auto row = parameterPresentation(info);
        const auto key = row.value(QStringLiteral("key")).toString();
        row.insert(QStringLiteral("value"), parameterValue(key));
        row.insert(QStringLiteral("exposed"), isExposed(key));
        list.append(row);
    }
    return list;
}

QVariantList BrushStudioModel::settingSections() const {
    QVariantList list;
    for (const char* name : brush::parameterSections()) {
        const std::string_view section(name);
        QVariantList rows;
        for (const auto& info : brush::parameterRegistry()) {
            const char* group = brush::parameterSection(info.name);
            if (group && section == group) rows.append(parameterPresentation(info));
        }
        list.append(QVariantMap{
            {QStringLiteral("title"), QString::fromUtf8(name)},
            {QStringLiteral("rows"), rows},
            {QStringLiteral("tipFirst"), section == "Brush Tip"},
            {QStringLiteral("textureFirst"), section == "Texture"},
        });
    }
    return list;
}

QVariantMap BrushStudioModel::settingState() const {
    QVariantMap values;
    int changed = 0;
    bool hasUnsupported = false;
    QLocale locale;
    locale.setNumberOptions(locale.numberOptions() | QLocale::OmitGroupSeparator);
    const auto* selected = selectedComponentData();
    // One capability pass for the whole readback. Asking per row would re-run
    // the document validator dozens of times on every slider drag.
    const auto capability = drawing::inspectNativeBrush(m_document);
    const auto parameterReason = [&](std::string_view name) -> QString {
        const bool realistic = m_document.engine == brush::Engine::Realistic;
        if (realistic ? !drawing::realisticSupportsParameter(name)
                      : !drawing::digitalSupportsParameter(name))
            return QString::fromStdString(drawing::digitalParameterReason(m_document, name));
        if (const auto* found = capability.find("parameter:" + std::string(name)))
            return QString::fromStdString(found->message);
        return {};
    };
    QString componentSupport;
    if (selected) {
        if (m_document.engine == brush::Engine::Realistic && selected->kind != ComponentKind::ProceduralShape) {
            componentSupport = tr("Realistic paint uses the physical tip and paint controls, not this mark component.");
        } else if (!drawing::digitalSupportsComponentKind(selected->kind)) {
            componentSupport = QString::fromStdString(
                drawing::digitalComponentReason(m_document, selected->id));
        } else if (const auto* found = capability.find("component:" + selected->id)) {
            componentSupport = QString::fromStdString(found->message);
        }
    }
    for (const auto& info : brush::parameterRegistry()) {
        const auto key = QString::fromUtf8(info.name);
        const double value = parameterValue(key);
        const bool available = parameterApplies(info, selected);
        const bool differs = available && value != info.defaultValue;
        changed += differs ? 1 : 0;
        QString reason;
        if (!available) reason = tr("Select a component that has this setting.");
        else if (info.scope == brush::ParameterScope::Component && !componentSupport.isEmpty())
            reason = componentSupport;
        else reason = parameterReason(info.name);
        const bool supported = available && reason.isEmpty();
        values.insert(key, QVariantMap{
            {QStringLiteral("value"), value},
            {QStringLiteral("text"), locale.toString(value, 'g', QLocale::FloatingPointShortest)},
            {QStringLiteral("available"), available},
            {QStringLiteral("supported"), supported},
            {QStringLiteral("reason"), reason},
            {QStringLiteral("changed"), differs},
            {QStringLiteral("resetEnabled"), available && supported && differs},
        });
        if (available && !supported) hasUnsupported = true;
    }
    return {{QStringLiteral("values"), values}, {QStringLiteral("changedCount"), changed},
            {QStringLiteral("hasUnsupported"), hasUnsupported}};
}

bool BrushStudioModel::setParameterText(const QString& key, const QString& text) {
    bool ok = false;
    // Use the same locale as the displayed value and reject ambiguity rather
    // than truncating a fractional value or passing NaN into the document.
    const double value = QLocale().toDouble(text, &ok);
    if (!ok) return fail(tr("Enter a number for '%1'.").arg(key));
    return setParameterValue(key, value);
}

double BrushStudioModel::parameterValue(const QString& key) const {
    const std::string name = key.toStdString();
    const auto* info = brush::findParameter(name);
    if (!info) return 0.0;
    if (info->scope == brush::ParameterScope::Brush) {
        return brush::BrushEvaluator::baseParameter(m_document, name);
    }
    if (m_selectedIndex < 0 || std::size_t(m_selectedIndex) >= m_document.components.size()) {
        return info->defaultValue;
    }
    const auto& component = m_document.components[std::size_t(m_selectedIndex)];
    if (name == "component-opacity") return component.opacity * 100.0;
    if (name == "component-weight") return component.weight;
    for (const auto& setting : kTransformSettings) {
        if (name == setting.parameter) return (component.transform.*setting.field) * setting.units;
    }
    return component.parameters.value(name, info->defaultValue);
}

bool BrushStudioModel::setParameterValue(const QString& key, double value) {
    const auto* info = brush::findParameter(key.toStdString());
    if (!info) return fail(QStringLiteral("There is no brush setting called '%1'.").arg(key));
    if (!brush::parameterInRange(*info, value)) {
        return fail(QStringLiteral("'%1' must be between %2 and %3.")
                    .arg(key).arg(info->minimum).arg(info->maximum));
    }
    if (info->scope == brush::ParameterScope::Brush && !drawing::digitalSupportsParameter(info->name)) {
        return fail(QString::fromStdString(drawing::digitalParameterReason(m_document, info->name)));
    }
    if (info->scope == brush::ParameterScope::Component) {
        const auto id = selectedId();
        if (id.isEmpty()) return fail(QStringLiteral("Select a component before editing '%1'.").arg(key));
        if (key == QStringLiteral("component-opacity")) return setComponentOpacity(id, value / 100.0);
        if (key == QStringLiteral("component-weight")) return setComponentWeight(id, value);
        for (const auto& setting : kTransformSettings) {
            if (key == QLatin1String(setting.parameter)) {
                return setComponentTransform(id, QString::fromLatin1(setting.key), value / setting.units);
            }
        }
        if (key == QStringLiteral("tip-shape")) {
            auto* component = editableComponent(id);
            if (!component) return false;
            if (component->kind != ComponentKind::ProceduralShape || value != std::trunc(value)) {
                return fail(QStringLiteral("Tip shape must be a built-in shape on a procedural component."));
            }
            if (component->parameters.value(info->name, info->defaultValue) != value) {
                return edit("Component tip shape", [&] { component->parameters.set(info->name, value); });
            }
        } else {
            return fail(QStringLiteral("There is no component editor for '%1'.").arg(key));
        }
    } else if (m_document.parameters.value(info->name, info->defaultValue) != value) {
        return edit("Change setting", [&] { return m_document.setParameter(info->name, value); });
    }
    clearError();
    return true;
}

QVariantMap BrushStudioModel::parameterInfo(const QString& key) const {
    const auto* info = brush::findParameter(key.toStdString());
    if (!info) return {};
    auto row = parameterPresentation(*info);
    row.insert(QStringLiteral("value"), parameterValue(key));
    return row;
}

// ---- exposure ---------------------------------------------------------------

QVariantList BrushStudioModel::exposedProperties() const {
    QVariantList list;
    for (const auto* property : m_document.visibleExposed()) {
        const brush::ParameterInfo* info = brush::findParameter(property->parameter);
        QVariantMap map;
        map.insert(QStringLiteral("key"), QString::fromStdString(property->parameter));
        map.insert(QStringLiteral("label"), QString::fromStdString(
            property->label.empty() && info ? std::string(info->label) : property->label));
        map.insert(QStringLiteral("customLabel"), !property->label.empty());
        map.insert(QStringLiteral("section"),
                   QString::fromStdString(brush::effectiveSection(*property)));
        map.insert(QStringLiteral("order"), property->order);
        map.insert(QStringLiteral("control"), QString::fromUtf8(controlName(property->control)));
        const QString support = QString::fromStdString(
            brush::findParameter(property->parameter)
                ? drawing::digitalParameterReason(m_document, property->parameter) : std::string{});
        map.insert(QStringLiteral("supported"), support.isEmpty());
        map.insert(QStringLiteral("supportReason"), support);
        map.insert(QStringLiteral("hasRange"), property->hasRangeOverride);
        map.insert(QStringLiteral("minimum"), property->hasRangeOverride && info
                                                   ? property->minimumOverride : info ? info->minimum : 0.0);
        map.insert(QStringLiteral("maximum"), property->hasRangeOverride && info
                                                   ? property->maximumOverride : info ? info->maximum : 1.0);
        list.append(map);
    }
    return list;
}

QVariantMap BrushStudioModel::exposureState() const {
    QStringList keys;
    QVariantMap entries;
    for (const auto& property : exposedProperties()) {
        const auto key = property.toMap().value(QStringLiteral("key")).toString();
        keys.append(key);
        entries.insert(key, property);
    }
    // Relabeling an entry only changes its readback, not the delegate model
    // or the positions of its buttons in the scrolling exposure page.
    return {{QStringLiteral("keys"), keys}, {QStringLiteral("entries"), entries}};
}

QVariantList BrushStudioModel::exposureCandidates() const {
    QVariantList list;
    for (const auto& info : brush::parameterRegistry()) {
        const auto key = QString::fromUtf8(info.name);
        if (isExposed(key) || !drawing::digitalSupportsParameter(info.name)) continue;
        list.append(QVariantMap{
            {QStringLiteral("key"), key},
            {QStringLiteral("label"), tr("%1 · %2").arg(QString::fromUtf8(info.label), QString::fromUtf8(brush::parameterSection(info.name)))},
        });
    }
    return list;
}

bool BrushStudioModel::isExposed(const QString& key) const {
    const auto name = key.toStdString();
    for (const auto& property : m_document.exposed) {
        if (property.parameter == name) return property.visible;
    }
    return false;
}

bool BrushStudioModel::expose(const QString& key) {
    const brush::ParameterInfo* info = brush::findParameter(key.toStdString());
    if (!info) {
        fail(QStringLiteral("There is no brush setting called '%1'.").arg(key));
        return false;
    }
    if (isExposed(key)) {
        clearError();
        return true;
    }
    return edit("Expose setting", [this, info] {
        brush::ExposedProperty property;
        property.parameter = info->name;
        property.order = int(m_document.exposed.size());
        return m_document.expose(std::move(property));
    });
}

bool BrushStudioModel::unexpose(const QString& key) {
    if (!isExposed(key)) return fail(QStringLiteral("'%1' is not exposed.").arg(key));
    return edit("Hide setting", [this, &key] { return m_document.unexpose(key.toStdString()); });
}

bool BrushStudioModel::setExposure(const QString& key, const QVariantMap& fields) try {
    const auto name = key.toStdString();
    const auto* info = brush::findParameter(name);
    const auto it = std::ranges::find(m_document.exposed, name, &brush::ExposedProperty::parameter);
    if (!info || it == m_document.exposed.end()) return fail(QStringLiteral("'%1' is not exposed.").arg(key));

    auto next = *it;
    double low = next.hasRangeOverride ? next.minimumOverride : info->minimum;
    double high = next.hasRangeOverride ? next.maximumOverride : info->maximum;
    bool rangeEdited = false;
    for (auto field = fields.cbegin(); field != fields.cend(); ++field) {
        const auto& k = field.key();
        const auto& v = field.value();
        if (k == QStringLiteral("label") || k == QStringLiteral("section")) {
            if (v.typeId() != QMetaType::QString) return fail(QStringLiteral("'%1' must be text.").arg(k));
            (k == QStringLiteral("label") ? next.label : next.section) = v.toString().toStdString();
        } else if (k == QStringLiteral("order")) {
            bool ok;
            const double order = v.toDouble(&ok);
            if (!ok || !std::isfinite(order) || order != std::trunc(order) ||
                order < std::numeric_limits<int>::min() || order > std::numeric_limits<int>::max()) {
                return fail(QStringLiteral("Exposure order must be a whole number in range."));
            }
            next.order = static_cast<int>(order);
        } else if (k == QStringLiteral("control")) {
            if (!brush::parseControlType(v.toString().toStdString(), &next.control)) {
                return fail(QStringLiteral("That exposure control is not valid."));
            }
        } else if (k == QStringLiteral("minimum") || k == QStringLiteral("maximum")) {
            bool ok;
            const double value = v.toDouble(&ok);
            if (!ok || !brush::parameterInRange(*info, value)) {
                return fail(QStringLiteral("The exposure range must stay within the brush setting's range."));
            }
            (k == QStringLiteral("minimum") ? low : high) = value;
            rangeEdited = true;
        } else if (k != QStringLiteral("hasRange")) {
            return fail(QStringLiteral("There is no exposure field called '%1'.").arg(k));
        }
    }
    const auto hasRange = fields.constFind(QStringLiteral("hasRange"));
    if (hasRange != fields.cend()) {
        if (hasRange->typeId() != QMetaType::Bool) return fail(QStringLiteral("Exposure range must be on or off."));
        next.hasRangeOverride = hasRange->toBool();
    } else if (rangeEdited) {
        next.hasRangeOverride = true;
    }
    if (rangeEdited || next.hasRangeOverride) {
        if (!brush::parameterInRange(*info, low) || !brush::parameterInRange(*info, high) || low > high) {
            return fail(QStringLiteral("Set an exposure minimum and maximum in order, within the brush setting's range."));
        }
        next.minimumOverride = low;
        next.maximumOverride = high;
    }
    return changeSetting("Edit exposed setting", *it, std::move(next));
} catch (const std::bad_alloc&) { return historyMemoryError(); }

bool BrushStudioModel::moveExposure(const QString& key, int delta) try {
    if (!delta) return fail(QStringLiteral("Specify a position to move the exposed setting to."));
    if (m_document.exposed.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return fail(QStringLiteral("Too many exposed settings to order."));
    }
    const auto name = key.toStdString();
    std::vector<brush::ExposedProperty*> ordered;
    ordered.reserve(m_document.exposed.size());
    for (auto& property : m_document.exposed) ordered.push_back(&property);
    std::sort(ordered.begin(), ordered.end(),
              [](const auto* a, const auto* b) { return brush::exposedLess(*a, *b); });
    const auto from = std::ranges::find_if(ordered, [&](const auto* p) { return p->parameter == name; });
    if (from == ordered.end()) return fail(QStringLiteral("'%1' is not exposed.").arg(key));
    const auto target = static_cast<std::int64_t>(from - ordered.begin()) + delta;
    if (target < 0 || target >= static_cast<std::int64_t>(ordered.size()) ||
        brush::effectiveSection(*ordered[static_cast<std::size_t>(target)]) != brush::effectiveSection(**from)) {
        return fail(QStringLiteral("An exposed setting can only move inside its own section."));
    }
    return edit("Move exposed setting", [&] {
        const auto to = ordered.begin() + static_cast<std::ptrdiff_t>(target);
        if (to > from) std::rotate(from, from + 1, to + 1);
        else std::rotate(to, from, from + 1);
        for (std::size_t i = 0; i < ordered.size(); ++i) ordered[i]->order = static_cast<int>(i);
    });
} catch (const std::bad_alloc&) { return historyMemoryError(); }

void BrushStudioModel::resetExposure() {
    edit("Reset creator exposure", [this] {
        m_document.exposed.clear();
        int order = 0;
        for (const std::string_view key : drawing::recommendedDigitalControls()) {
            brush::ExposedProperty property;
            property.parameter = std::string(key);
            property.order = order++;
            m_document.expose(std::move(property));
        }
    });
}

bool BrushStudioModel::fail(const QString& message) {
    m_error = message;
    emit errorChanged();
    return false;
}

void BrushStudioModel::clearError() {
    if (m_error.isEmpty()) return;
    m_error.clear();
    emit errorChanged();
}

QString BrushStudioModel::validationSummary() const {
    const brush::ValidationResult result = m_document.validate();
    return QString::fromStdString(result.summary());
}

} // namespace komapaint
