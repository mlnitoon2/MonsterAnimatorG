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
	if player.current_frame != 1:
		quit(6)
		return
	player.restart()
	player.pause()
	if player.current_frame != 0:
		quit(7)
		return
	player.stop()
	panel.queue_free()
	await process_frame
	quit(0)
