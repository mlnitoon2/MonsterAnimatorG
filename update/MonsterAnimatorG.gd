class_name MonsterAnimatorG
extends Node2D
## Standalone MAGX (10) player. Example:
## var animation = MonsterAnimatorG.play("res://monster.bin", $Panel, Vector2(320, 240))

const MAGIC := 0x5847414d
const VERSION := 10
const NO_BONE := 0xffffffff
const MAX_PAYLOAD := 128 * 1024 * 1024

class Reader:
	var bytes: PackedByteArray
	var offset := 0
	var valid := true

	func _init(data: PackedByteArray) -> void:
		bytes = data

	func remaining() -> int:
		return bytes.size() - offset

	func u8() -> int:
		if remaining() < 1:
			valid = false
			return 0
		var v := int(bytes[offset])
		offset += 1
		return v

	func varuint() -> int:
		var value := 0
		for i in range(5):
			var b := u8()
			if not valid or (i == 4 and b > 15):
				valid = false
				return 0
			value |= (b & 127) << (i * 7)
			if b < 128:
				if i > 0 and b == 0:
					valid = false
				return value
		valid = false
		return 0

	func u32() -> int:
		if remaining() < 4:
			valid = false
			return 0
		var v := bytes.decode_u32(offset)
		offset += 4
		return v

	func u64() -> int:
		if remaining() < 8:
			valid = false
			return 0
		var v := bytes.decode_u64(offset)
		offset += 8
		return v

	func f32() -> float:
		if remaining() < 4:
			valid = false
			return 0.0
		var v := bytes.decode_float(offset)
		offset += 4
		if not is_finite(v) or absf(v) > 1000000.0:
			valid = false
		return v

	func blob(limit: int) -> PackedByteArray:
		var n := u32()
		if not valid or n > limit or n > remaining():
			valid = false
			return PackedByteArray()
		var v := bytes.slice(offset, offset + n)
		offset += n
		return v

	func name_string() -> String:
		return blob(1024).get_string_from_utf8()

	func pose() -> Array:
		var p := Vector2(f32(), f32())
		var angle := f32()
		var s := Vector2(f32(), f32())
		var alpha := f32()
		if alpha < 0.0 or alpha > 1.0:
			valid = false
		# Explicit signed local axes match the editor, including reflections.
		var c := cos(angle)
		var sn := sin(angle)
		return [Transform2D(Vector2(c, sn) * s.x, Vector2(-sn, c) * s.y, p), alpha]

var clip_names: PackedStringArray = []
var current_clip: String = ""
var bpm := 120.0
var _fade_source: Dictionary = {}
var _fade_duration := 0.0
var _fade_elapsed := 0.0
static var _bin_cache: Dictionary = {}
const CLIP_FIELDS := [
	"builddate", "creationdate", "loop", "fps", "canvas_size", "atlases",
	"atlas_paths", "bones", "sprites", "meshes", "frames", "spring_tracks", "effects"
]
var _clip_data: Array[Dictionary] = []
var _asset_root := "res://"
var builddate: int
var creationdate: int
var loop := true
var fps := 30
var canvas_size := Vector2.ONE
var bones: Array = []
var sprites: Array = []
var meshes: Dictionary = {}
var effects: Dictionary = {}
var spring_tracks: Dictionary = {}
var frames: Array = []
var atlases: Array[Texture2D] = []
var atlas_paths: Array[String] = []
var current_frame := 0
var playing := false
var playback_speed := 1.0
var _clock := 0.0
var _target: Control
var _requested_size := Vector2.ZERO
var _world_bones: Array[Transform2D] = []
var _world_alpha: Array[float] = []

## Returns a player owned by the panel, or null on failure. Zero size fits the panel.
static func play(bin_path: String, panel: Control, target_size: Vector2 = Vector2.ZERO, asset_root: String = "res://", clip_name: String = "") -> Node2D:
	if not is_instance_valid(panel):
		push_error("MonsterAnimatorG: a valid Panel or Control is required")
		return null
	var player = new()
	if not player.load_bin(bin_path, asset_root, clip_name):
		player.free()
		return null
	player._target = panel
	player._requested_size = target_size
	panel.add_child(player)
	panel.resized.connect(player._fit)
	player._fit()
	player.restart()
	return player

func _ready() -> void:
	set_process(playing)

func _fail(reason: String) -> bool:
	push_error("MonsterAnimatorG: " + reason)
	return false

static func _valid_asset_path(path: String) -> bool:
	if path.is_empty() or path.contains("\\") or path.contains(":"):
		return false
	for i in range(path.length()):
		var code := path.unicode_at(i)
		if code < 32 or code == 127:
			return false
	for part in path.split("/", true):
		if part.is_empty() or part == "." or part == "..":
			return false
	return true

static func _texture(path: String) -> Texture2D:
	if ResourceLoader.exists(path, "Texture2D"):
		return load(path) as Texture2D
	# Standalone runtime: downloaded textures under user:// are not imported resources.
	if not FileAccess.file_exists(path):
		return null
	var image := Image.load_from_file(path)
	if image == null or image.is_empty():
		return null
	return ImageTexture.create_from_image(image)

## Load a packed file; use play() for automatically attaching and starting playback.
func load_bin(bin_path: String, asset_root: String = "res://", clip_name: String = "") -> bool:
	var modified := FileAccess.get_modified_time(bin_path)
	var cached: Dictionary = _bin_cache.get(bin_path, {})
	if cached.get("modified") == modified and cached["root"] == asset_root:
		var index: int = cached["active"] if clip_name.is_empty() else cached["names"].find(clip_name)
		if index < 0:
			return _fail("unknown clip: " + clip_name)
		return _select_entry(cached["entries"], cached["names"], index, asset_root)

	var file := FileAccess.open(bin_path, FileAccess.READ)
	if file == null:
		return _fail("could not open " + bin_path)
	if file.get_length() < 16 or file.get_length() > 256 * 1024 * 1024:
		return _fail("invalid file size")
	var data := file.get_buffer(file.get_length())
	if not load_bytes(data, asset_root, clip_name):
		return false
	_bin_cache[bin_path] = {
		"modified": modified, "root": asset_root, "active": data.decode_u32(8),
		"entries": _clip_data, "names": clip_names
	}
	return true

func load_bytes(data: PackedByteArray, asset_root: String = "res://", clip_name: String = "") -> bool:
	if data.size() < 20 or data.size() > 256 * 1024 * 1024:
		return _fail("invalid project size")
	var r := Reader.new(data)
	if r.u32() != MAGIC or r.u32() != VERSION:
		return _fail("unsupported BIN format; MAGX required")
	var active := r.u32()
	var count := r.u32()
	if not r.valid or count < 1 or count > 128 or active >= count:
		return _fail("invalid clip directory")
	var rig_blocks: Array[PackedByteArray] = []
	var rig_count := r.u32()
	if not r.valid or rig_count < 1 or rig_count > count:
		return _fail("invalid rig directory")
	for i in range(rig_count):
		var block := r.blob(MAX_PAYLOAD + 1024 * 1024)
		if not r.valid or block.size() < 4 or block.decode_u32(0) > MAX_PAYLOAD:
			return _fail("invalid rig block")
		rig_blocks.append(block)
	var entries: Array[Dictionary] = []
	var names := PackedStringArray()
	var total := 0
	for i in range(count):
		var name := r.name_string()
		var tempo := r.f32()
		var rig_id := r.u32()
		var payload := r.blob(MAX_PAYLOAD + 1024 * 1024)
		if not r.valid or name.is_empty() or names.has(name) or tempo < 20 or tempo > 400 or rig_id >= rig_blocks.size() or payload.size() < 4 or payload.decode_u32(0) < 48:
			return _fail("invalid clip entry")
		var rig := rig_blocks[rig_id]
		var raw_length := payload.decode_u32(0) + rig.decode_u32(0)
		if raw_length > MAX_PAYLOAD:
			return _fail("clip data too large")
		var metadata := r.blob(MAX_PAYLOAD + 1024 * 1024)
		if not r.valid or metadata.size() < 4 or metadata.decode_u32(0) < 12 or metadata.decode_u32(0) > MAX_PAYLOAD:
			return _fail("invalid clip metadata")
		total += raw_length + metadata.decode_u32(0)
		if total > 256 * 1024 * 1024:
			return _fail("project data too large")
		var entry := {"name":name,"bpm":tempo,"data":payload,"rig":rig}
		names.append(name)
		entries.append(entry)
		var meta_raw := metadata.slice(4).decompress(metadata.decode_u32(0), FileAccess.COMPRESSION_DEFLATE)
		if meta_raw.size() != metadata.decode_u32(0):
			return _fail("invalid compressed metadata")
		var m := Reader.new(meta_raw)
		var shared := m.u32()
		var tracks := m.u32()
		if not m.valid or shared > 1 or tracks > 1024:
			return _fail("invalid IK metadata")
		for j in range(tracks):
			m.u32() # tip
			var keys := m.u32()
			if not m.valid or keys < 1 or keys > 100000:
				return _fail("invalid IK track")
			for k in range(keys):
				m.u32() # frame
				var visible := m.u32()
				if not m.valid or visible > 1:
					return _fail("invalid IK key")
				if visible == 1:
					m.f32()
					m.f32()
					if m.u32() > 1:
						return _fail("invalid IK bend")
				var easing := m.u32()
				var direction := m.u32()
				var x1 := m.f32()
				var y1 := m.f32()
				var x2 := m.f32()
				var y2 := m.f32()
				if not m.valid or easing > 13 or direction > 3 or x1 < 0 or x1 > 1 or x2 < 0 or x2 > 1 or absf(y1) > 10 or absf(y2) > 10:
					return _fail("invalid IK curve")
		var mesh_count := m.u32()
		if mesh_count > 10000:
			return _fail("too many meshes")
		var mesh_data := {}
		for j in range(mesh_count):
			var sprite_name := m.name_string()
			var first := m.name_string()
			var second := m.name_string()
			var parent := m.name_string()
			var divisions := m.u32()
			var vertical := m.u32()
			var a := Transform2D(Vector2(m.f32(), m.f32()), Vector2(m.f32(), m.f32()), Vector2(m.f32(), m.f32()))
			var b := Transform2D(Vector2(m.f32(), m.f32()), Vector2(m.f32(), m.f32()), Vector2(m.f32(), m.f32()))
			if not m.valid or sprite_name.is_empty() or mesh_data.has(sprite_name) or (first == second and (vertical & 2) != 0) or divisions < 2 or divisions > 32 or vertical > 7 or (vertical & 6) == 6:
				return _fail("invalid mesh")
			var rigid := (vertical & 2) != 0
			var split := m.f32() if rigid else 0.5
			if rigid and (divisions != 2 or split < 0.01 or split > 0.99):
				return _fail("invalid rigid split")
			var vertices: Array[Vector3] = []
			var vertex_count := m.u32()
			if vertex_count != (divisions + 1) * 2:
				return _fail("invalid mesh vertex count")
			for v in range(vertex_count):
				var vertex := Vector3(m.f32(), m.f32(), m.f32())
				if not m.valid or absf(vertex.x) > 2 or absf(vertex.y) > 2 or vertex.z < 0 or vertex.z > 1:
					return _fail("invalid mesh vertex")
				vertices.append(vertex)
			var deform := {}
			if (vertical & 4) != 0:
				var key_count := m.u32()
				if key_count < 1 or key_count > 100000:
					return _fail("invalid mesh key count")
				var prior := -1
				for k in range(key_count):
					var frame := m.u32()
					if frame <= prior or frame >= 100000:
						return _fail("invalid mesh key frame")
					prior = frame
					var offsets: Array[Vector2] = []
					for v in range(vertex_count):
						var point := Vector2(m.f32(), m.f32())
						if not m.valid or not point.is_finite() or absf(point.x) > 2 or absf(point.y) > 2:
							return _fail("invalid mesh key offset")
						offsets.append(point)
					deform[frame] = offsets
			mesh_data[sprite_name] = {"first":first,"second":second,"parent":parent,"divisions":divisions,"vertical":(vertical & 1) != 0,"rigid":rigid,"split":split,"a":a,"b":b,"vertices":vertices,"deform":deform}
		entry["meshes"] = mesh_data
		# Translation-follow constraints are baked into sampled sprite poses on export.
		# The runtime ignores their editor metadata.
		if m.remaining() >= 4 and m.bytes.decode_u32(m.offset) == 0x314c4f46:
			m.u32()
			var follow_count := m.u32()
			if follow_count < 1 or follow_count > 10000:
				return _fail("invalid follow metadata")
			for j in range(follow_count):
				var sprite_name := m.name_string()
				var bone_name := m.name_string()
				m.f32()
				m.f32()
				if sprite_name.is_empty() or bone_name.is_empty() or m.u32() > 1 or not m.valid:
					return _fail("invalid follow binding")
		# Smart-bone dials are editor-only; their effects are baked into frames.
		if m.remaining() >= 4 and m.bytes.decode_u32(m.offset) == 0x31544d53:
			if m.u32() != 0x31544d53:
				return _fail("unknown clip metadata")
			var smart := m.blob(MAX_PAYLOAD)
			if smart.size() < 4 or smart.decode_u32(0) < 1 or smart.decode_u32(0) > 128:
				return _fail("invalid smart bone metadata")
		var springs: Dictionary = {}
		if m.remaining() >= 4 and m.bytes.decode_u32(m.offset) == 0x31525053:
			m.u32()
			var spring_count := m.u32()
			if spring_count < 1 or spring_count > 1024:
				return _fail("invalid spring count")
			for j in range(spring_count):
				var spring_name := m.name_string()
				var frequency := m.f32()
				var damping := m.f32()
				var limit := m.f32()
				var length := m.f32()
				var direction := m.f32()
				if not m.valid or spring_name.is_empty() or springs.has(spring_name) or not is_finite(frequency) or not is_finite(damping) or not is_finite(limit) or not is_finite(length) or not is_finite(direction):
					return _fail("invalid spring binding")
				if frequency < 0.5 or frequency > 12.0 or damping < 0.05 or damping > 2.0 or limit < 0.0 or limit > 1.570797 or length < 1.0 or length > 8192.0 or absf(direction) > 6.283186:
					return _fail("invalid spring settings")
				springs[spring_name] = [frequency, damping, limit, length, direction]
		entry["springs"] = springs
		var fx := {"emit": [], "colors": {}}
		if m.remaining() >= 4:
			if m.u32() != 0x3158464d:
				return _fail("unknown effects")
			var ne := m.u32()
			if ne > 32:
				return _fail("too many emitters")
			for j in range(ne):
				var anchor := m.name_string()
				var artwork := m.name_string()
				var values := PackedFloat32Array()
				for k in range(10):
					var value := m.f32()
					if not is_finite(value) or absf(value) > 4096:
						return _fail("invalid emitter")
					values.append(value)
				if values[0] < 1 or values[0] > 120 or values[1] < 0.04999 or values[1] > 12 or values[0]*values[1] > 256.001:
					return _fail("invalid emission rate")
				fx.emit.append([anchor,artwork,values])
			var nt := m.u32()
			if nt > 10000:
				return _fail("too many tints")
			for j in range(nt):
				var target := m.name_string()
				var nk := m.u32()
				if nk < 1 or nk > 100000 or nk*8 > m.remaining() or fx.colors.has(target):
					return _fail("invalid tint track")
				var track := {}
				for k in range(nk):
					var fi := m.u32()
					var rgb := m.u32()
					if rgb > 0xffffff or fi >= 100000 or track.has(fi):
						return _fail("invalid tint key")
					track[fi] = Color8(rgb>>16,(rgb>>8)&255,rgb&255)
				fx.colors[target] = track
		entry["effects"] = fx
		if not m.valid or m.remaining() != 0:
			return _fail("invalid metadata length")
	# SRC1 is editor-only. Never use absolute source paths to load game textures.
	if r.remaining() > 0:
		if r.u32() != 0x31435253:
			return _fail("unknown project metadata")
		var sources := r.blob(17 * 1024 * 1024)
		if not r.valid or sources.size() < 4 or sources.decode_u32(0) > 16 * 1024 * 1024 or total + sources.decode_u32(0) > 256 * 1024 * 1024:
			return _fail("invalid editor source metadata")
	if not r.valid or r.remaining() != 0:
		return _fail("trailing clip data")
	var index := active if clip_name.is_empty() else names.find(clip_name)
	if index < 0:
		return _fail("unknown clip: " + clip_name)
	return _select_entry(entries, names, index, asset_root)

func _select_entry(entries: Array[Dictionary], names: PackedStringArray, index: int, asset_root: String) -> bool:
	var entry := entries[index]
	if not _load_entry(entry, asset_root):
		return false
	_clip_data = entries
	clip_names = names
	current_clip = names[index]
	bpm = entry["bpm"]
	_fade_source.clear()
	_asset_root = asset_root
	return true

## Decode this island's tracks during setup, before the song starts.
func prepare_tracks(island_type: int) -> void:
	var prefix := "%d_" % island_type
	var changed := false
	for i in range(clip_names.size()):
		if clip_names[i].begins_with(prefix) and not _clip_data[i].has("decoded"):
			_load_entry(_clip_data[i], _asset_root)
			changed = true
	if changed:
		_load_entry(_clip_data[clip_names.find(current_clip)], _asset_root)

## Switch named animations without recreating the player or Panel.
func play_clip(name: String, restart_if_same: bool = true, blend_seconds: float = 0.0) -> bool:
	if name == current_clip:
		if restart_if_same:
			restart()
		return true
	var index := clip_names.find(name)
	if index < 0 or index >= _clip_data.size():
		return _fail("unknown clip: " + name)
	var entry := _clip_data[index]
	var previous: Dictionary = {}
	if blend_seconds > 0.0 and is_finite(blend_seconds) and not frames.is_empty():
		previous = {"frame":frames[current_frame], "bones":bones, "sprites":sprites, "atlases":atlases, "canvas":canvas_size, "meshes":meshes,"index":current_frame, "springs":spring_tracks,"effects":effects}
	if not _load_entry(entry, _asset_root):
		return false
	current_clip = name
	bpm = entry["bpm"]
	_fade_source = previous
	_fade_duration = clampf(blend_seconds, 0.0, 60.0) if not previous.is_empty() else 0.0
	_fade_elapsed = 0.0
	restart()
	return true

## Crossfade from the last displayed outgoing pose into the incoming animation.
func blend_to(name: String, seconds: float = 0.2) -> bool:
	return play_clip(name, true, seconds)

func _load_entry(entry: Dictionary, asset_root: String) -> bool:
	# Share immutable decoded samples. Playback clocks and blend state stay local.
	if entry.has("decoded"):
		pause()
		for field in CLIP_FIELDS:
			set(field, entry["decoded"][field])
		seek(0)
		_fit()
		return true
	if not _load_entry_frames(entry, asset_root):
		return false
	var resolved := {}
	var definitions: Dictionary = entry.get("meshes", {})
	for sprite_name in definitions:
		var m: Dictionary = definitions[sprite_name].duplicate()
		var sprite_id := _named_index(sprites, sprite_name)
		var first := _named_index(bones, m["first"])
		var second := _named_index(bones, m["second"])
		if sprite_id < 0 or first < 0 or second < 0 or (first == second and m.get("rigid", false)):
			return _fail("mesh binding has missing or ambiguous names")
		var parent: int = sprites[sprite_id]["bone"]
		if (parent == NO_BONE and m["parent"] != "") or (parent != NO_BONE and bones[parent]["name"] != m["parent"]):
			return _fail("mesh parent mismatch")
		m["first_id"] = first
		m["second_id"] = second
		m["samples"] = {}
		resolved[sprite_id] = m
	meshes = resolved
	effects = {"emit": [], "colors": {}, "fps":fps}
	var fx: Dictionary = entry["effects"]
	for emitter in fx.emit:
		var b := _named_index(bones, emitter[0])
		var s := _named_index(sprites, emitter[1])
		if b < 0 or s < 0:
			return _fail("unknown emitter binding")
		effects.emit.append([b,s,emitter[2]])
	for target in fx.colors:
		var s := _named_index(sprites,target)
		var indices: Array = fx.colors[target].keys()
		indices.sort()
		if s < 0 or indices.back() >= frames.size():
			return _fail("invalid tint binding")
		effects.colors[s] = [indices,fx.colors[target]]
	if not _prepare_springs(entry.get("springs", {})):
		return false
	var decoded := {}
	for field in CLIP_FIELDS:
		decoded[field] = get(field)
	entry["decoded"] = decoded
	return true

# Derived playback cache only: no source poses or BIN keys are overwritten.
func _prepare_springs(definitions: Dictionary) -> bool:
	spring_tracks = {}
	var resolved: Dictionary = {}
	for spring_name in definitions:
		var id := _named_index(bones, spring_name)
		if id < 0 or bones[id]["parent"] == NO_BONE:
			return _fail("spring binding has missing or root bone")
		resolved[id] = definitions[spring_name]
	if frames.size() < 2:
		return true
	var ordered := resolved.keys()
	ordered.sort()
	for id in ordered:
		var settings: Array = resolved[id]
		var parent: int = bones[id]["parent"]
		var pivots: Array[Vector2] = []
		var tips: Array[Vector2] = []
		var parents: Array[Transform2D] = []
		var virtual_tip := Vector2.from_angle(settings[4]) * float(settings[3])
		for f in range(frames.size()):
			var world: Array[Transform2D] = []
			for b in range(id + 1):
				var local: Transform2D = frames[f]["bones"][b][0]
				if spring_tracks.has(b):
					local = _spring_rotate(local, spring_tracks[b][f])
				var p: int = bones[b]["parent"]
				world.append(local if p == NO_BONE else world[p] * local)
			pivots.append(world[id].origin)
			tips.append(world[id] * virtual_tip)
			parents.append(world[parent])
		var omega := TAU * float(settings[0])
		var steps := maxi(1, ceili(240.0 / fps))
		var dt := 1.0 / fps / steps
		var divisor := 1.0 + 2.0 * float(settings[1]) * omega * dt + omega * omega * dt * dt
		var state: Array[Vector2] = [tips[0], Vector2.ZERO]
		if loop:
			var cycles := clampi(ceili(3.0 * fps / frames.size()), 2, 24)
			for pass_index in range(cycles):
				for f in range(1, tips.size()):
					_spring_advance(state, tips[f - 1], tips[f], steps, dt, omega, divisor)
				_spring_advance(state, tips[-1], tips[0], steps, dt, omega, divisor)
		var offsets := PackedFloat32Array()
		offsets.resize(frames.size())
		for f in range(frames.size()):
			if f > 0:
				_spring_advance(state, tips[f - 1], tips[f], steps, dt, omega, divisor)
			if f == 0 and not loop:
				continue
			var p := parents[f]
			if absf(p.determinant()) < 0.00000001:
				continue
			var inv := p.affine_inverse()
			var ideal := inv.basis_xform(tips[f] - pivots[f])
			var actual := inv.basis_xform(state[0] - pivots[f])
			var length_squared := ideal.length_squared()
			if length_squared >= 0.00000001:
				offsets[f] = clampf(atan2(ideal.cross(actual), maxf(length_squared * 0.25, ideal.dot(actual))), -float(settings[2]), float(settings[2]))
		spring_tracks[id] = offsets
	return true

static func _spring_advance(state: Array[Vector2], start: Vector2, finish: Vector2, steps: int, dt: float, omega: float, divisor: float) -> void:
	for step in range(1, steps + 1):
		var target := start.lerp(finish, float(step) / steps)
		state[1] = (state[1] + dt * omega * omega * (target - state[0])) / divisor
		state[0] += dt * state[1]

static func _spring_rotate(pose: Transform2D, angle: float) -> Transform2D:
	# Rotate basis in parent space without rotating the bone's translation.
	return Transform2D(pose.x.rotated(angle), pose.y.rotated(angle), pose.origin)

func _named_index(items: Array, target_name: String) -> int:
	var found := -1
	for i in range(items.size()):
		if items[i]["name"] == target_name:
			if found >= 0:
				return -1
			found = i
	return found

func _load_entry_frames(entry: Dictionary, asset_root: String) -> bool:
	var body_block: PackedByteArray = entry["data"]
	var rig_block: PackedByteArray = entry["rig"]
	var body_size := body_block.decode_u32(0)
	var rig_size := rig_block.decode_u32(0)
	var body := body_block.slice(4).decompress(body_size, FileAccess.COMPRESSION_DEFLATE)
	var rig := PackedByteArray()
	if rig_size > 0:
		rig = rig_block.slice(4).decompress(rig_size, FileAccess.COMPRESSION_DEFLATE)
	if body.size() != body_size or body_size < 48 or rig.size() != rig_size:
		return _fail("invalid compressed clip or rig")
	var raw := body.slice(0, 48)
	raw.append_array(rig)
	raw.append_array(body.slice(48))
	return _load_raw(raw, asset_root)

static func _read_delta(r: Reader, previous: PackedInt64Array) -> Array:
	var mask := r.u8()
	if mask == 0 or mask >= 64:
		r.valid = false
		return []
	var words := previous.duplicate()
	var raw := PackedByteArray()
	raw.resize(24)
	for i in range(6):
		if mask & (1 << i):
			var diff := r.varuint()
			if diff == 0:
				r.valid = false
				return []
			words[i] ^= diff
		raw.encode_u32(i * 4, words[i])
	var reader := Reader.new(raw)
	var pose := reader.pose()
	if not reader.valid:
		r.valid = false
	return [words, pose]

func _load_raw(raw: PackedByteArray, asset_root: String) -> bool:
	var r := Reader.new(raw)
	var new_builddate := r.u64()
	var new_creationdate := r.u64()
	var new_loop := r.u32()
	var new_fps := r.u32()
	var w := r.u32()
	var h := r.u32()
	var na := r.u32()
	var nb := r.u32()
	var ns := r.u32()
	var nf := r.u32()
	if not r.valid or new_loop > 1 or new_fps < 1 or new_fps > 240 or w < 1 or h < 1 or w > 8192 or h > 8192 or na > 64 or nb > 1024 or ns > 10000 or nf < 1 or nf > 100000:
		return _fail("invalid animation metadata")
	var new_atlases: Array[Texture2D] = []
	var new_bones: Array = []
	var new_sprites: Array = []
	var new_frames: Array = []
	var new_paths: Array[String] = []
	for i in range(na):
		var path := r.name_string()
		var aw := r.u32()
		var ah := r.u32()
		if not r.valid or not _valid_asset_path(path) or aw < 1 or ah < 1 or aw > 8192 or ah > 8192:
			return _fail("invalid atlas path or dimensions")
		var texture := _texture(asset_root.path_join(path))
		if texture == null or texture.get_size() != Vector2(aw, ah):
			return _fail("missing atlas or incorrect dimensions: " + path)
		new_atlases.append(texture)
		new_paths.append(path)
	for i in range(nb):
		var bone_name := r.name_string()
		var parent := r.u32()
		if not r.valid or (parent != NO_BONE and parent >= i):
			return _fail("invalid bone hierarchy")
		new_bones.append({"name": bone_name, "parent": parent})
	for i in range(ns):
		var sprite_name := r.name_string()
		var atlas := r.u32()
		var bone := r.u32()
		var x := r.u32()
		var y := r.u32()
		var cw := r.u32()
		var ch := r.u32()
		var pivot := Vector2(r.f32(), r.f32())
		if not r.valid or atlas >= na or (bone != NO_BONE and bone >= nb) or cw == 0 or ch == 0:
			return _fail("invalid sprite")
		var tex_size := new_atlases[atlas].get_size()
		if x + cw > tex_size.x or y + ch > tex_size.y:
			return _fail("sprite crop outside atlas")
		new_sprites.append({"name": sprite_name, "atlas": atlas, "bone": bone,
			"crop": Rect2(x, y, cw, ch), "pivot": pivot})
	if nf * (4 + 24 * nb) > MAX_PAYLOAD:
		return _fail("expanded frame data too large")
	var event_count := r.u32()
	if event_count > nf:
		return _fail("invalid event count")
	var identity := PackedInt64Array([0, 0, 0, 0x3f800000, 0x3f800000, 0x3f800000])
	var bone_words: Array[PackedInt64Array] = []
	var sprite_words: Array[PackedInt64Array] = []
	var bone_poses: Array = []
	var sprite_poses: Array = []
	for i in range(nb):
		bone_words.append(identity)
		bone_poses.append([Transform2D.IDENTITY, 1.0])
	for i in range(ns):
		sprite_words.append(identity)
		sprite_poses.append([Transform2D.IDENTITY, 1.0])
	var order := PackedInt32Array()
	var event_frame := 0
	var expanded := 0
	for event in range(event_count + 1):
		var next_frame := nf
		if event < event_count:
			var gap := r.varuint()
			if not r.valid or (event > 0 and gap == 0) or gap >= nf - event_frame:
				return _fail("invalid frame gap")
			event_frame += gap
			next_frame = event_frame
		var visible: Array = []
		for id in order:
			visible.append([id, sprite_poses[id]])
		var sample := {"bones":bone_poses.duplicate(), "sprites":visible}
		var run := next_frame - new_frames.size()
		expanded += run * (4 + 24 * nb + 28 * order.size())
		if expanded > MAX_PAYLOAD:
			return _fail("expanded frame data too large")
		for i in range(run):
			new_frames.append(sample)
		if event == event_count:
			break
		var changes := r.varuint()
		if changes > nb:
			return _fail("invalid bone event count")
		var seen := {}
		for j in range(changes):
			var id := r.varuint()
			if not r.valid or id >= nb or seen.has(id):
				return _fail("invalid bone event")
			seen[id] = true
			var value := _read_delta(r, bone_words[id])
			if not r.valid:
				return _fail("invalid bone channels")
			bone_words[id] = value[0]
			bone_poses[id] = value[1]
		var changed := r.u8()
		if changed > 1:
			return _fail("invalid draw order flag")
		if changed == 1:
			order = PackedInt32Array()
			var n := r.varuint()
			if n > ns:
				return _fail("invalid draw order length")
			seen.clear()
			for j in range(n):
				var id := r.varuint()
				if not r.valid or id >= ns or seen.has(id):
					return _fail("invalid draw order")
				seen[id] = true
				order.append(id)
		var sprite_changes := r.varuint()
		if sprite_changes > ns or (changes == 0 and changed == 0 and sprite_changes == 0):
			return _fail("invalid sprite event count")
		seen.clear()
		for j in range(sprite_changes):
			var id := r.varuint()
			if not r.valid or id >= ns or seen.has(id):
				return _fail("invalid sprite event")
			seen[id] = true
			var value := _read_delta(r, sprite_words[id])
			if not r.valid:
				return _fail("invalid sprite channels")
			sprite_words[id] = value[0]
			sprite_poses[id] = value[1]
	# Authored keys are editor-only; the sampled poses above already include IK.
	var metadata_size := r.u32()
	if not r.valid or metadata_size != r.remaining():
		return _fail("invalid editor metadata size")
	r.offset += metadata_size
	if not r.valid or r.remaining() != 0:
		return _fail("trailing or invalid frame data")
	pause()
	builddate = new_builddate
	creationdate = new_creationdate
	loop = new_loop == 1
	fps = new_fps
	canvas_size = Vector2(w, h)
	atlases = new_atlases
	atlas_paths = new_paths
	bones = new_bones
	sprites = new_sprites
	meshes = {}
	frames = new_frames
	_world_bones.resize(nb)
	_world_alpha.resize(nb)
	seek(0)
	_fit()
	return true

func _fit() -> void:
	if not is_instance_valid(_target):
		return
	var bounds := _requested_size if _requested_size.x > 0 and _requested_size.y > 0 else _target.size
	var factor := maxf(0.0, minf(bounds.x / canvas_size.x, bounds.y / canvas_size.y))
	scale = Vector2.ONE * factor
	position = (_target.size - canvas_size * factor) * 0.5
	queue_redraw()

func set_target_size(target_size: Vector2) -> void:
	_requested_size = target_size
	_fit()

## Adjust animation playback independently of the BIN's authored FPS.
func set_speed(multiplier: float) -> void:
	if is_finite(multiplier) and multiplier > 0.0:
		playback_speed = clampf(multiplier, 0.05, 8.0)

func restart() -> void:
	seek(0)
	resume()

func pause() -> void:
	playing = false
	set_process(false)

func resume() -> void:
	playing = not frames.is_empty()
	set_process(playing)

func stop() -> void:
	_fade_source.clear()
	pause()
	seek(0)

func seek(frame_index: int) -> void:
	if frames.is_empty():
		return
	current_frame = clampi(frame_index, 0, frames.size() - 1)
	_clock = float(current_frame) / fps
	queue_redraw()

func _process(delta: float) -> void:
	if not playing or frames.is_empty():
		return
	var fading := not _fade_source.is_empty()
	if fading:
		_fade_elapsed += delta
		if _fade_elapsed >= _fade_duration:
			_fade_source.clear()
		queue_redraw()
	_clock += delta * playback_speed
	var duration := float(frames.size()) / fps
	if loop:
		_clock = fposmod(_clock, duration)
	elif _clock >= duration:
		_clock = duration
		if _fade_source.is_empty():
			pause()
	var next := mini(int(_clock * fps), frames.size() - 1)
	if next != current_frame:
		current_frame = next
		queue_redraw()

func _draw() -> void:
	if frames.is_empty():
		return
	var amount := 1.0
	if not _fade_source.is_empty():
		amount = clampf(_fade_elapsed / maxf(_fade_duration, 0.0001), 0.0, 1.0)
		var old_size: Vector2 = _fade_source["canvas"]
		var factor := minf(canvas_size.x / old_size.x, canvas_size.y / old_size.y)
		var adjustment := Transform2D(0.0, Vector2.ONE * factor, 0.0, (canvas_size - old_size * factor) * 0.5)
		_draw_sample(_fade_source["frame"], _fade_source["bones"], _fade_source["sprites"], _fade_source["atlases"], 1.0 - amount, adjustment, _fade_source["meshes"], _fade_source["index"], _fade_source.get("springs", {}), _fade_source["effects"])
	_draw_sample(frames[current_frame], bones, sprites, atlases, amount, Transform2D.IDENTITY, meshes, current_frame, spring_tracks, effects)
	draw_set_transform_matrix(Transform2D.IDENTITY)

func _draw_sample(frame: Dictionary, rig_bones: Array, rig_sprites: Array, rig_atlases: Array, weight: float, adjustment: Transform2D, rig_meshes: Dictionary, sample_index: int, rig_springs: Dictionary, fx: Dictionary) -> void:
	_world_bones.resize(rig_bones.size())
	_world_alpha.resize(rig_bones.size())
	for i in range(rig_bones.size()):
		var p: Array = frame["bones"][i]
		var parent: int = rig_bones[i]["parent"]
		var transform_local: Transform2D = p[0]
		if rig_springs.has(i):
			transform_local = _spring_rotate(transform_local, rig_springs[i][sample_index])
		var alpha: float = p[1]
		if parent != NO_BONE:
			transform_local = _world_bones[parent] * transform_local
			alpha *= _world_alpha[parent]
		_world_bones[i] = transform_local
		_world_alpha[i] = alpha
	for entry in frame["sprites"]:
		var sprite: Dictionary = rig_sprites[entry[0]]
		var pose: Array = entry[1]
		var t: Transform2D = pose[0]
		var alpha: float = pose[1] * weight
		var bone: int = sprite["bone"]
		if bone != NO_BONE:
			t = _world_bones[bone] * t
			alpha *= _world_alpha[bone]
		if alpha <= 0.0:
			continue
		var modulation := _tint(fx,entry[0],sample_index,alpha)
		var crop: Rect2 = sprite["crop"]
		var pivot: Vector2 = sprite["pivot"]
		if rig_meshes.has(entry[0]):
			var m: Dictionary = rig_meshes[entry[0]]
			var texture: Texture2D = rig_atlases[sprite["atlas"]]
			var ta: Transform2D = _world_bones[m["first_id"]] * m["a"] * pose[0]
			var tb: Transform2D = _world_bones[m["second_id"]] * m["b"] * pose[0]
			if m.get("rigid",false):
				var split: float = m["split"]
				for part in range(2):
					var start := 0.0 if part == 0 else split
					var length := split if part == 0 else 1.0 - split
					var offset := Vector2(0,start) if m["vertical"] else Vector2(start,0)
					var size := Vector2(1,length) if m["vertical"] else Vector2(length,1)
					var region := Rect2(crop.position + offset * crop.size, size * crop.size)
					draw_set_transform_matrix(adjustment * (ta if part == 0 else tb))
					draw_texture_rect_region(texture, Rect2(offset * crop.size - pivot, region.size), region, modulation, false, true)
				continue
			# Each deformation is identical across instances at the same clip frame.
			var samples: Dictionary = m["samples"]
			draw_set_transform_matrix(adjustment)
			if samples.has(sample_index):
				draw_mesh(samples[sample_index], texture, Transform2D.IDENTITY, modulation)
				continue
			var points := PackedVector2Array()
			var uvs := PackedVector2Array()
			var offsets_a: Array = []
			var offsets_b: Array = []
			var blend := 0.0
			var deform: Dictionary = m.get("deform", {})
			if not deform.is_empty():
				var keys := deform.keys()
				var lo: int = keys[0]
				var hi: int = keys.back()
				for key in keys:
					if key <= sample_index:
						lo = key
					if key >= sample_index:
						hi = key
						break
				if sample_index >= hi:
					lo = hi
				if sample_index <= lo:
					hi = lo
				if hi != lo:
					blend = float(sample_index - lo) / float(hi - lo)
					blend = blend * blend * (3.0 - 2.0 * blend)
				offsets_a = deform[lo]
				offsets_b = deform[hi]
			var n: int = m["divisions"]
			for i in range(n + 1):
				var w := float(i) / n
				for j in range(2):
					var uv := Vector2(float(j), w) if m["vertical"] else Vector2(w, float(j))
					var vertex: Vector3 = m["vertices"][i*2+j]
					var offset := Vector2(vertex.x, vertex.y)
					if not offsets_a.is_empty():
						var start_offset: Vector2 = offsets_a[i*2+j]
						offset = start_offset.lerp(offsets_b[i*2+j], blend)
					var local_point := (uv + offset) * crop.size - pivot
					points.append((ta * local_point).lerp(tb * local_point, vertex.z))
					uvs.append((crop.position + uv * crop.size) / texture.get_size())
			var indices := PackedInt32Array()
			for i in range(n):
				var v := i * 2
				indices.append_array([v, v+1, v+2, v+1, v+3, v+2])
			var arrays := []
			arrays.resize(Mesh.ARRAY_MAX)
			arrays[Mesh.ARRAY_VERTEX] = points
			arrays[Mesh.ARRAY_TEX_UV] = uvs
			arrays[Mesh.ARRAY_INDEX] = indices
			var mesh := ArrayMesh.new()
			mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
			samples[sample_index] = mesh
			draw_mesh(mesh, texture, Transform2D.IDENTITY, modulation)
			continue
		draw_set_transform_matrix(adjustment * t)
		draw_texture_rect_region(rig_atlases[sprite["atlas"]], Rect2(-pivot, crop.size),
			crop, modulation, false, true)

	var base := 0
	for emitter in fx.emit:
		var b: int = emitter[0]
		var s: int = emitter[1]
		var v: PackedFloat32Array = emitter[2]
		var count := ceili(snappedf(v[0]*v[1],0.000001))
		var clock := sample_index*v[0]/float(fx.fps)
		var source: Dictionary = rig_sprites[s]
		var region: Rect2 = source.crop
		for i in range(count):
			var serial := floori(clock)-posmod(floori(clock)-i,count)
			var age := (clock-serial)/v[0]
			var u := age/v[1]
			if u >= 1:
				continue
			var angle := deg_to_rad(v[3]+v[4]*((((serial+4096)*613+base*17)%997)/997.0-0.5))
			var distance := age*v[2]*(0.8+0.4*(((serial+4096)*317+base*17)%997)/997.0)
			var pos := Vector2.from_angle(angle)*distance+Vector2(0,0.5*v[5]*age*age)
			var pose := Transform2D(deg_to_rad(v[8]*age),Vector2.ONE*lerpf(v[6],v[7],u),0.0,pos)
			draw_set_transform_matrix(adjustment*_world_bones[b]*pose)
			draw_texture_rect_region(rig_atlases[source.atlas],Rect2(-source.pivot,region.size),region,_tint(fx,s,sample_index,weight*_world_alpha[b]*v[9]*(1-u)),false,true)
		base += count

static func _tint(fx: Dictionary, sprite_id: int, index: int, alpha: float) -> Color:
	var color := Color.WHITE
	if fx.colors.has(sprite_id):
		var keys: Array = fx.colors[sprite_id][0]
		var colors: Dictionary = fx.colors[sprite_id][1]
		var n := keys.bsearch(index,false)
		var start: int = keys[n-1] if n else 0
		color = colors.get(start,Color.WHITE)
		if n < keys.size():
			color = color.lerp(colors[keys[n]],float(index-start)/(keys[n]-start))
	color.a = alpha
	return color
