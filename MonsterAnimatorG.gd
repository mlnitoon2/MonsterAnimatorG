class_name MonsterAnimatorG
extends Node2D
## Standalone MAG3/MAG4/MAG5/MAG6/MAG7/MAG8/MAG9 player. Example:
## var animation = MonsterAnimatorG.play("res://monster.bin", $Panel, Vector2(320, 240))

const MAGIC := 0x3447414d
const VERSION := 4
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
		return [Transform2D(angle, s, 0.0, p), alpha]

var clip_names: PackedStringArray = []
var current_clip: String = ""
var bpm := 120.0
var _fade_source: Dictionary = {}
var _fade_duration := 0.0
var _fade_elapsed := 0.0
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
static func play(bin_path: String, panel: Control, target_size: Vector2 = Vector2.ZERO, asset_root: String = "res://", clip_name: String = "") -> MonsterAnimatorG:
	if not is_instance_valid(panel):
		push_error("MonsterAnimatorG: a valid Panel or Control is required")
		return null
	var player := MonsterAnimatorG.new()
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
	var image := Image.load_from_file(path)
	if image == null or image.is_empty():
		return null
	return ImageTexture.create_from_image(image)

## Load a packed file; use play() for automatically attaching and starting playback.
func load_bin(bin_path: String, asset_root: String = "res://", clip_name: String = "") -> bool:
	var file := FileAccess.open(bin_path, FileAccess.READ)
	if file == null:
		return _fail("could not open " + bin_path)
	if file.get_length() < 16 or file.get_length() > 256 * 1024 * 1024:
		return _fail("invalid file size")
	return load_bytes(file.get_buffer(file.get_length()), asset_root, clip_name)

func load_bytes(data: PackedByteArray, asset_root: String = "res://", clip_name: String = "") -> bool:
	if data.size() < 4:
		return _fail("truncated animation")
	var magic := data.decode_u32(0)
	if magic != 0x3547414d and magic != 0x3647414d and magic != 0x3747414d and magic != 0x3847414d and magic != 0x3947414d:
		if not clip_name.is_empty() and clip_name != "idle":
			return _fail("legacy BIN has only the idle clip")
		if not _load_single(data, asset_root):
			return false
		_clip_data = []
		clip_names = PackedStringArray(["idle"])
		current_clip = "idle"
		bpm = 120.0
		_fade_source.clear()
		_asset_root = asset_root
		return true
	if data.size() > 256 * 1024 * 1024:
		return _fail("project too large")
	var r := Reader.new(data)
	r.u32()
	var version := r.u32()
	if not ((magic == 0x3547414d and version == 5) or (magic == 0x3647414d and version == 6) or (magic == 0x3747414d and version == 7) or (magic == 0x3847414d and version == 8) or (magic == 0x3947414d and version == 9)):
		return _fail("unsupported project version")
	var active := r.u32()
	var count := r.u32()
	if not r.valid or count < 1 or count > 128 or active >= count:
		return _fail("invalid clip directory")
	var rig_blocks: Array[PackedByteArray] = []
	if version >= 7:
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
		if version == 5:
			r.name_string() # Discard the obsolete audio reference.
		var rig_id := r.u32() if version >= 7 else -1
		var payload := r.blob(MAX_PAYLOAD + 1024 * 1024)
		if not r.valid or name.is_empty() or names.has(name) or tempo < 20 or tempo > 400:
			return _fail("invalid clip entry")
		var entry := {"name":name,"bpm":tempo,"data":payload}
		if version >= 7:
			if rig_id < 0 or rig_id >= rig_blocks.size() or payload.size() < 4 or payload.decode_u32(0) < 48:
				return _fail("invalid clip block")
			var rig := rig_blocks[rig_id]
			var raw_length := payload.decode_u32(0) + rig.decode_u32(0)
			if raw_length > MAX_PAYLOAD:
				return _fail("clip data too large")
			total += raw_length
			entry["rig"] = rig
		else:
			if payload.size() < 16 or payload.decode_u32(0) != 0x3447414d or payload.decode_u32(4) != 4:
				return _fail("invalid clip payload")
			total += payload.decode_u32(8)
		if total > 256 * 1024 * 1024:
			return _fail("project data too large")
		names.append(name)
		entries.append(entry)
		if version >= 6:
			var shared := r.u32()
			var tracks := r.u32()
			if not r.valid or shared > 1 or tracks > 1024:
				return _fail("invalid IK metadata")
			for j in range(tracks):
				r.u32() # tip
				var keys := r.u32()
				if not r.valid or keys < 1 or keys > 100000:
					return _fail("invalid IK track")
				for k in range(keys):
					r.u32() # frame
					var visible := r.u32()
					if not r.valid or visible > 1:
						return _fail("invalid IK key")
					if visible == 1:
						r.f32()
						r.f32()
						if r.u32() > 1:
							return _fail("invalid IK bend")
					var easing := r.u32()
					var direction := r.u32()
					var x1 := r.f32()
					var y1 := r.f32()
					var x2 := r.f32()
					var y2 := r.f32()
					if not r.valid or easing > 12 or direction > 3 or x1 < 0 or x1 > 1 or x2 < 0 or x2 > 1 or absf(y1) > 10 or absf(y2) > 10:
						return _fail("invalid IK curve")
		if version >= 8:
			var mesh_count := r.u32()
			if mesh_count > 10000:
				return _fail("too many meshes")
			var mesh_data := {}
			for j in range(mesh_count):
				var sprite_name := r.name_string()
				var first := r.name_string()
				var second := r.name_string()
				var parent := r.name_string()
				var divisions := r.u32()
				var vertical := r.u32()
				var a := Transform2D(Vector2(r.f32(), r.f32()), Vector2(r.f32(), r.f32()), Vector2(r.f32(), r.f32()))
				var b := Transform2D(Vector2(r.f32(), r.f32()), Vector2(r.f32(), r.f32()), Vector2(r.f32(), r.f32()))
				if not r.valid or sprite_name.is_empty() or mesh_data.has(sprite_name) or first == second or divisions < 2 or divisions > 32 or vertical > 1:
					return _fail("invalid mesh")
				var vertices: Array[Vector3] = []
				if version >= 9:
					var vertex_count := r.u32()
					if vertex_count != (divisions + 1) * 2:
						return _fail("invalid mesh vertex count")
					for v in range(vertex_count):
						var vertex := Vector3(r.f32(), r.f32(), r.f32())
						if not r.valid or absf(vertex.x) > 2 or absf(vertex.y) > 2 or vertex.z < 0 or vertex.z > 1:
							return _fail("invalid mesh vertex")
						vertices.append(vertex)
				else:
					for v in range((divisions + 1) * 2):
						vertices.append(Vector3(0, 0, float(floori(float(v) / 2.0)) / divisions))
				mesh_data[sprite_name] = {"first":first,"second":second,"parent":parent,"divisions":divisions,"vertical":vertical == 1,"a":a,"b":b,"vertices":vertices}
			entry["meshes"] = mesh_data
	if not r.valid or r.remaining() != 0:
		return _fail("trailing clip data")
	var index := active if clip_name.is_empty() else names.find(clip_name)
	if index < 0:
		return _fail("unknown clip: " + clip_name)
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
		previous = {"frame":frames[current_frame], "bones":bones, "sprites":sprites, "atlases":atlases, "canvas":canvas_size, "meshes":meshes}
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
	if not _load_entry_frames(entry, asset_root):
		return false
	var resolved := {}
	var definitions: Dictionary = entry.get("meshes", {})
	for sprite_name in definitions:
		var m: Dictionary = definitions[sprite_name].duplicate()
		var sprite_id := _named_index(sprites, sprite_name)
		var first := _named_index(bones, m["first"])
		var second := _named_index(bones, m["second"])
		if sprite_id < 0 or first < 0 or second < 0 or first == second:
			return _fail("mesh binding has missing or ambiguous names")
		var parent: int = sprites[sprite_id]["bone"]
		if (parent == NO_BONE and m["parent"] != "") or (parent != NO_BONE and bones[parent]["name"] != m["parent"]):
			return _fail("mesh parent mismatch")
		m["first_id"] = first
		m["second_id"] = second
		resolved[sprite_id] = m
	meshes = resolved
	return true

func _named_index(items: Array, target_name: String) -> int:
	var found := -1
	for i in range(items.size()):
		if items[i]["name"] == target_name:
			if found >= 0:
				return -1
			found = i
	return found

func _load_entry_frames(entry: Dictionary, asset_root: String) -> bool:
	if not entry.has("rig"):
		return _load_single(entry["data"], asset_root)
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
	return _load_raw(raw, 4, asset_root)

func _load_single(data: PackedByteArray, asset_root: String) -> bool:
	var header := Reader.new(data)
	var signature := header.u32()
	var version := header.u32()
	if not ((signature == MAGIC and version == VERSION) or (signature == 0x3347414d and version == 3)):
		return _fail("unsupported file signature or version")
	var raw_size := header.u32()
	var packed_size := header.u32()
	if not header.valid or raw_size < 48 or raw_size > MAX_PAYLOAD or packed_size != header.remaining():
		return _fail("invalid compressed size")
	var raw := data.slice(16).decompress(raw_size, FileAccess.COMPRESSION_DEFLATE)
	if raw.size() != raw_size:
		return _fail("zlib decompression failed")
	return _load_raw(raw, version, asset_root)

func _load_raw(raw: PackedByteArray, version: int, asset_root: String) -> bool:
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
	if nf * (4 + 24 * nb) > r.remaining():
		return _fail("truncated frame data")
	for i in range(nf):
		var bone_poses: Array = []
		for j in range(nb):
			bone_poses.append(r.pose())
		var count := r.u32()
		if not r.valid or count > ns or count * 28 > r.remaining():
			return _fail("invalid visible sprite count")
		var sprite_poses: Array = []
		var seen := {}
		for j in range(count):
			var id := r.u32()
			var pose := r.pose()
			if not r.valid or id >= ns or seen.has(id):
				return _fail("invalid or duplicate sprite pose")
			seen[id] = true
			sprite_poses.append([id, pose])
		new_frames.append({"bones": bone_poses, "sprites": sprite_poses})
	if version == 4:
		# Editor-only sparse keys and easing; runtime draws the baked frames.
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
		_draw_sample(_fade_source["frame"], _fade_source["bones"], _fade_source["sprites"], _fade_source["atlases"], 1.0 - amount, adjustment, _fade_source["meshes"])
	_draw_sample(frames[current_frame], bones, sprites, atlases, amount, Transform2D.IDENTITY, meshes)
	draw_set_transform_matrix(Transform2D.IDENTITY)

func _draw_sample(frame: Dictionary, rig_bones: Array, rig_sprites: Array, rig_atlases: Array, weight: float, adjustment: Transform2D, rig_meshes: Dictionary) -> void:
	_world_bones.resize(rig_bones.size())
	_world_alpha.resize(rig_bones.size())
	for i in range(rig_bones.size()):
		var p: Array = frame["bones"][i]
		var parent: int = rig_bones[i]["parent"]
		var transform_local: Transform2D = p[0]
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
		var crop: Rect2 = sprite["crop"]
		var pivot: Vector2 = sprite["pivot"]
		if rig_meshes.has(entry[0]):
			var m: Dictionary = rig_meshes[entry[0]]
			var texture: Texture2D = rig_atlases[sprite["atlas"]]
			var ta: Transform2D = _world_bones[m["first_id"]] * m["a"] * pose[0]
			var tb: Transform2D = _world_bones[m["second_id"]] * m["b"] * pose[0]
			var points := PackedVector2Array()
			var uvs := PackedVector2Array()
			var n: int = m["divisions"]
			for i in range(n + 1):
				var w := float(i) / n
				for j in range(2):
					var uv := Vector2(float(j), w) if m["vertical"] else Vector2(w, float(j))
					var vertex: Vector3 = m["vertices"][i*2+j]
					var local_point := (uv + Vector2(vertex.x, vertex.y)) * crop.size - pivot
					points.append((ta * local_point).lerp(tb * local_point, vertex.z))
					uvs.append((crop.position + uv * crop.size) / texture.get_size())
			draw_set_transform_matrix(adjustment)
			for i in range(n):
				for ids in [[i*2,i*2+1,i*2+2],[i*2+1,i*2+3,i*2+2]]:
					var triangle := PackedVector2Array([points[ids[0]],points[ids[1]],points[ids[2]]])
					var coords := PackedVector2Array([uvs[ids[0]],uvs[ids[1]],uvs[ids[2]]])
					draw_polygon(triangle, PackedColorArray([Color(1,1,1,alpha)]), coords, texture)
			continue
		draw_set_transform_matrix(adjustment * t)
		draw_texture_rect_region(rig_atlases[sprite["atlas"]], Rect2(-pivot, crop.size),
			crop, Color(1.0, 1.0, 1.0, alpha), false, true)
