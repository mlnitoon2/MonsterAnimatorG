#include "editor_internal.hpp"

namespace magwin {
void bindSelectedMesh() {
    auto selected = selectedTarget();
    if (!selected || selected->bone) {
        throw std::runtime_error(
            "Select the actual leg sprite in Sprites before clicking Bind bend.");
    }
    BOOL a = FALSE, b = FALSE;
    auto first = GetDlgItemInt(mainWindow, MeshFirst, &a, FALSE),
         second = GetDlgItemInt(mainWindow, MeshSecond, &b, FALSE);
    if (!a || !b || first < 1 || second < 1 || first > model.bones.size() ||
        second > model.bones.size()) {
        throw std::runtime_error("Enter two 1-based bone indices.");
    }
    if (std::any_of(follows.begin(), follows.end(),
                    [&](const auto& f) { return f.sprite == model.sprites[spriteIndex].name; })) {
        throw std::runtime_error("Clear translation follow before binding a mesh.");
    }
    auto reference = mag::constrainedFrame(model, frameIndex, ikTracks);
    auto mode = SendDlgItemMessageW(mainWindow, MeshAxis, CB_GETCURSEL, 0, 0);
    bool rigid = mode >= 2, vertical = mode % 2 == 0;
    float split = -1;
    if (rigid && textOf(RigidSplit) != L"auto") {
        split = fieldFloat(RigidSplit, 0.01f, 0.99f);
    }
    auto binding =
        rigid
            ? mag::bindRigid(model, reference, spriteIndex, first - 1, second - 1, vertical, split)
            : mag::bindMesh(model, reference, spriteIndex, first - 1, second - 1, vertical, 12);
    remember();
    std::erase_if(meshes, [&](const auto& m) { return m.sprite == binding.sprite; });
    meshes.push_back(std::move(binding));
    dirty = true;
    refreshTimeline();
    SendDlgItemMessageW(mainWindow, MeshEdit, CB_SETCURSEL, rigid ? 0 : 1, 0);
    status((rigid ? L"Rigid split bound: " : L"Mesh bound: ") +
           wide(model.sprites[spriteIndex].name) + L" (" + wide(model.bones[first - 1].name) +
           L" / " + wide(model.bones[second - 1].name) + L"). Save BIN to retain the binding.");
}
void clearSelectedMesh() {
    if (spriteIndex < 0) {
        return;
    }
    remember();
    std::erase_if(meshes,
                  [&](const auto& m) { return m.sprite == model.sprites[spriteIndex].name; });
    dirty = true;
    refreshTimeline();
}
int selectedMesh() {
    if (spriteIndex < 0 || renameBone) {
        return -1;
    }
    for (int i = 0; i < static_cast<int>(meshes.size()); ++i) {
        if (meshes[i].sprite == model.sprites[spriteIndex].name &&
            mag::validMesh(model, meshes[i])) {
            return i;
        }
    }
    return -1;
}
const mag::SpritePose* visibleSprite(const mag::Frame& f, std::uint32_t id) {
    for (const auto& p : f.sprites) {
        if (p.sprite == id) {
            return &p;
        }
    }
    return nullptr;
}
void moveMeshEdit(POINT p) {
    if (meshDrag < 0) {
        return;
    }
    auto& mesh = meshes.at(meshDrag);
    auto f = previewFrame(frameIndex);
    auto entry = visibleSprite(f, static_cast<std::uint32_t>(spriteIndex));
    if (!entry) {
        return;
    }
    auto r = rigRect();
    auto pos = canvasPoint(p);
    auto mode = SendDlgItemMessageW(mainWindow, MeshEdit, CB_GETCURSEL, 0, 0);
    if ((mode == 1 || mode == 3) && meshVertex >= 0) {
        try {
            if (mode == 3) {
                auto sampled = mag::sampleMesh(mesh, frameIndex);
                mag::moveMeshVertex(model, f, *entry, sampled, meshVertex, pos.X, pos.Y);
                if (mesh.deformationKeys.empty() && frameIndex != 0) {
                    mesh.deformationKeys[0] = mesh.vertices;
                }
                mesh.deformationKeys[frameIndex] = std::move(sampled.vertices);
            } else {
                mag::moveMeshVertex(model, f, *entry, mesh, meshVertex, pos.X, pos.Y);
            }
            meshChanged = true;
        } catch (const std::exception&) {
            status(L"Cannot move vertex in this singular pose.");
        }
    } else if (mode == 2) {
        auto points = mag::meshVertices(model, f, *entry, mag::sampleMesh(mesh, frameIndex));
        float scale = r.Width / model.width;
        for (std::size_t i = 0; i < points.size(); ++i) {
            float distance =
                std::hypot(p.x - r.X - points[i].x * scale, p.y - r.Y - points[i].y * scale);
            if (distance < 30) {
                auto& v = mesh.vertices[i];
                auto next =
                    std::lerp(v.weight, meshBrush, std::clamp(1 - distance / 30, 0.0f, 1.0f));
                if (next != v.weight) {
                    v.weight = next;
                    meshChanged = true;
                }
            }
        }
    }
    repaint();
}
bool beginMeshEdit(POINT p) {
    auto mode = SendDlgItemMessageW(mainWindow, MeshEdit, CB_GETCURSEL, 0, 0);
    if (mode <= 0 || inspectorPage != 3 ||
        SendDlgItemMessageW(mainWindow, PreviewMode, CB_GETCURSEL, 0, 0) != 0) {
        return false;
    }
    auto index = selectedMesh();
    if (index < 0) {
        status(L"Select a visible mesh sprite in the sprite list.");
        return true;
    }
    auto f = previewFrame(frameIndex);
    auto entry = visibleSprite(f, static_cast<std::uint32_t>(spriteIndex));
    if (!entry) {
        status(L"Mesh sprite is hidden on this frame.");
        return true;
    }
    if (meshes[index].rigid) {
        SendDlgItemMessageW(mainWindow, MeshEdit, CB_SETCURSEL, 0, 0);
        return false;
    }
    auto points = mag::meshVertices(
        model, f, *entry, mode == 1 ? meshes[index] : mag::sampleMesh(meshes[index], frameIndex));
    auto r = rigRect();
    float scale = r.Width / model.width;
    float nearest = mode == 2 ? 30 : 14;
    int vertex = -1;
    for (int i = 0; i < static_cast<int>(points.size()); ++i) {
        float d = std::hypot(p.x - r.X - points[i].x * scale, p.y - r.Y - points[i].y * scale);
        if (d < nearest) {
            nearest = d;
            vertex = i;
        }
    }
    if (vertex < 0) {
        return true;
    }
    if (mode == 2) {
        meshBrush = fieldFloat(MeshWeight, 0, 1);
    }
    meshDrag = index;
    meshVertex = vertex;
    meshOriginal = meshes[index];
    mag::initializeMeshVertices(meshes[index]);
    meshChanged = false;
    SetCapture(mainWindow);
    if (mode == 2) {
        moveMeshEdit(p);
    } else {
        repaint();
    }
    return true;
}
void finishMeshEdit(bool commit) {
    if (meshDrag < 0) {
        return;
    }
    auto index = meshDrag;
    meshDrag = -1;
    meshVertex = -1;
    auto edited = std::move(meshes[index]);
    meshes[index] = std::move(meshOriginal);
    if (commit && meshChanged) {
        remember();
        meshes[index] = std::move(edited);
        dirty = true;
        refreshTimeline();
        status(SendDlgItemMessageW(mainWindow, MeshEdit, CB_GETCURSEL, 0, 0) == 3
                   ? L"Mesh deformation key saved at this frame."
                   : L"Mesh edit saved. Undo restores the previous mesh.");
    }
    meshChanged = false;
    repaint();
}
void resetMeshWeights() {
    auto index = selectedMesh();
    if (index < 0) {
        return;
    }
    if (meshes[index].rigid) {
        status(L"Rigid joints have no mesh weights. Rebind to change the split.");
        return;
    }
    remember();
    if (SendDlgItemMessageW(mainWindow, MeshEdit, CB_GETCURSEL, 0, 0) == 3) {
        auto& mesh = meshes[index];
        mag::initializeMeshVertices(mesh);
        if (mesh.deformationKeys.empty() && frameIndex != 0) {
            mesh.deformationKeys[0] = mesh.vertices;
        }
        mesh.deformationKeys[frameIndex] = mesh.vertices;
        dirty = true;
        refreshTimeline();
        status(L"Rest shape keyed at the current frame.");
        return;
    }
    meshes[index].vertices.clear();
    meshes[index].deformationKeys.clear();
    mag::initializeMeshVertices(meshes[index]);
    dirty = true;
    refreshTimeline();
    status(L"Mesh geometry and weights reset to the original gradient.");
}

} // namespace magwin
