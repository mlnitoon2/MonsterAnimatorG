extends SceneTree

const Player = preload("res://MonsterAnimatorG.gd")

func _initialize() -> void:
	call_deferred("_run")

func _run() -> void:
	var args := OS.get_cmdline_user_args()
	if args.is_empty():
		quit(1)
		return
	var panel := Panel.new()
	panel.size = Vector2(320, 240)
	root.add_child(panel)
	var asset_root := "user://mag_fixture"
	DirAccess.make_dir_recursive_absolute(asset_root.path_join("gfx/monsters"))
	var image := Image.create(2, 1, false, Image.FORMAT_RGBA8)
	image.fill(Color.WHITE)
	if image.save_png(asset_root.path_join("gfx/monsters/1_sheet.png")) != OK:
		quit(8)
		return
	var player = Player.play(args[0], panel, Vector2(100, 80), asset_root)
	if player == null:
		quit(2)
		return
	player.pause()
	if player.builddate != 1700000001 or player.creationdate != 1700000000 or player.loop or player.fps != 24:
		quit(3)
		return
	if player.frames.size() != 2 or player.bones.size() != 2 or player.sprites.size() != 2 or player.atlases.size() != 1 or player.atlas_paths[0] != "gfx/monsters/1_sheet.png":
		quit(4)
		return
	if player.sprites[1]["crop"] != Rect2(1, 0, 1, 1) or player.bones[1]["parent"] != 0 or player.scale != Vector2(80, 80):
		quit(5)
		return
	player.seek(1)
	await process_frame
	if player.current_frame != 1 or player.frames[1]["sprites"][0][0] != 1 or player.frames[1]["sprites"][0][1][0].origin != Vector2(4,5):
		quit(6)
		return
	var horizontal: Transform2D = player.frames[1]["sprites"][0][1][0]
	if not horizontal.x.is_equal_approx(Vector2(cos(0.2), sin(0.2)) * -2.0) or not horizontal.y.is_equal_approx(Vector2(-sin(0.2), cos(0.2))):
		quit(21)
		return
	player.restart()
	player.pause()
	if player.current_frame != 0:
		quit(7)
		return
	player.stop()
	var multi = Player.play(args[0] + ".magx.bin", panel, Vector2(100, 80), asset_root, "singing")
	if multi == null:
		quit(9)
		return
	multi.pause()
	if multi.clip_names != PackedStringArray(["idle", "singing"]) or multi.current_clip != "singing" or multi.fps != 48 or multi.bpm != 96.0 or not multi.loop:
		quit(10)
		return
	if multi.atlas_paths[0] != "gfx/monsters/1_sheet.png" or multi.atlases.size() != 1:
		quit(23)
		return
	if multi.meshes.size() != 1 or not multi.meshes.has(1):
		quit(18)
		return
	var vertex: Vector3 = multi.meshes[1]["vertices"][0]
	if not is_equal_approx(vertex.x, 0.15) or not is_equal_approx(vertex.z, 0.35):
		quit(19)
		return
	multi.seek(1)
	var vertical: Transform2D = multi.frames[1]["sprites"][0][1][0]
	if not vertical.x.is_equal_approx(Vector2(cos(0.2), sin(0.2)) * 2.0) or not vertical.y.is_equal_approx(Vector2(sin(0.2), -cos(0.2))):
		quit(22)
		return
	await process_frame
	if not multi.play_clip("idle"):
		quit(11)
		return
	multi.pause()
	if not multi.meshes.is_empty() or multi.current_clip != "idle" or multi.fps != 24 or multi.loop or multi.current_frame != 0:
		quit(12)
		return
	multi.set_speed(2.0)
	multi.restart()
	multi._process(1.0 / 48.0)
	multi.pause()
	if multi.current_frame != 1 or multi.playback_speed != 2.0:
		quit(17)
		return
	multi.set_speed(1.0)
	if not multi.blend_to("singing", 0.1):
		quit(13)
		return
	multi.pause()
	if multi.current_clip != "singing" or multi._fade_source.is_empty():
		quit(14)
		return
	multi.resume()
	multi._process(0.2)
	if not multi._fade_source.is_empty():
		quit(15)
		return
	var follower = Player.play(args[0] + ".follow.bin", panel, Vector2(100, 80), asset_root)
	if follower == null:
		quit(24)
		return
	follower.pause()
	var start: Transform2D
	var end: Transform2D
	for e in follower.frames[0]["sprites"]:
		if e[0] == 0:
			start = e[1][0]
	for e in follower.frames[1]["sprites"]:
		if e[0] == 0:
			end = e[1][0]
	if not (end.origin - start.origin).is_equal_approx(Vector2(12, 0)) or not start.x.is_equal_approx(end.x) or not start.y.is_equal_approx(end.y):
		quit(25)
		return
	var rigid_player = Player.play(args[0] + ".rigid.bin", panel, Vector2(100, 80), asset_root)
	if rigid_player == null or not rigid_player.meshes.has(1):
		quit(26)
		return
	rigid_player.pause()
	if not rigid_player.meshes[1]["rigid"] or not is_equal_approx(rigid_player.meshes[1]["split"], 0.4):
		quit(27)
		return
	rigid_player.seek(1)
	await process_frame
	var steam = Player.play(args[0]+".fx.bin",panel,Vector2(100,80),asset_root)
	if steam == null or steam.effects.emit.size()!=1 or steam._tint(steam.effects,0,1,1.0)!=Color8(255,0,128):
		quit(28)
		return
	steam.pause()
	steam.seek(1)
	await process_frame
	panel.queue_free()
	await process_frame
	print("MAG_INTEROP_OK")
	quit(0)
