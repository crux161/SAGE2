    // --m8-self-test. Included inside class Lab: a list of steps, one attempt per
    // drawn frame, that drives the real widgets, map and viewport events.
    struct WorldTest {
        struct Step { const char* name; std::function<bool()> run; };
        std::vector<Step> steps;
        std::size_t at{};
        QElapsedTimer total, step;
        int quiet{}, frames{};
        Sage2GraphicsFrame frame{};
        QImage view;
        QJsonObject report, biomes, checks, windows;
        // Values one step leaves for a later one.
        double height{}, x{}, y{};
        std::uint32_t foliage{};
        std::uint64_t generated{};
    };
    std::unique_ptr<WorldTest> wt_;

    void worldExpect(bool ok, const char* what) {
        if (!ok) throw std::runtime_error(std::string("M8 editor: ") + what);
        wt_->checks[what] = true;
    }
    template<class T> T* worldControl(const QString& name) {
        for (auto w : findChildren<T*>()) if (w->accessibleName() == name) return w;
        throw std::runtime_error("M8 editor: no control named " + name.toStdString());
    }
    void worldClick(const QString& name) {
        auto b = worldControl<QAbstractButton>(name);
        if (!b->isEnabled()) throw std::runtime_error("M8 editor: control is disabled: " + name.toStdString());
        b->click();
    }
    void worldPress(QObject* target, QPointF p, Qt::MouseButton button, bool press = true, bool release = true) {
        const QPointF global = target == viewport_ ? viewport_->mapToGlobal(p) : static_cast<QWidget*>(target)->mapToGlobal(p);
        if (press) { QMouseEvent e(QEvent::MouseButtonPress, p, global, button, button, Qt::NoModifier); QCoreApplication::sendEvent(target, &e); }
        if (release) { QMouseEvent e(QEvent::MouseButtonRelease, p, global, button, Qt::NoButton, Qt::NoModifier); QCoreApplication::sendEvent(target, &e); }
    }
    Sage2WorldSurfaceSample worldSample(double x, double z) const {
        Sage2WorldSurfaceSample s{};
        if (!sampleWorld(x, z, s)) throw std::runtime_error("M8 editor: surface sample failed");
        return s;
    }
    std::size_t worldLayerSize() const { return worldLayers_.value(worldFile_).size(); }

    // Streaming idle for a while, then a few frames for the temporal filters.
    bool worldSettled(int converge = 12) {
        Sage2WorldStats s{};
        session_->check(session_->world.stats_get(session_->engine, &s), "M8 Qt stats");
        wt_->quiet = s.inflight_nodes == 0 && s.drawn_nodes > 0 ? wt_->quiet + 1 : 0;
        return wt_->quiet >= 8 + converge;
    }
    bool worldShot(const QString& name) {
        if (!wt_->frame.captured_bytes) { captureRequested_ = true; return false; }
        captureRequested_ = false;
        session_->capture(captures_ / (name.toStdString() + ".ppm"), wt_->frame);
        std::uint32_t bytes{};
        session_->check(session_->graphics.read_pixels(session_->engine, nullptr, 0, &bytes), "M8 Qt pixels");
        QImage image(static_cast<int>(wt_->frame.width), static_cast<int>(wt_->frame.height), QImage::Format_RGBA8888);
        session_->check(session_->graphics.read_pixels(session_->engine, image.bits(), bytes, &bytes), "M8 Qt pixels");
        image.convertTo(QImage::Format_RGB32); // the swapchain's alpha is not meaningful
        wt_->view = image;
        return true;
    }
    // QWidget::grab() cannot see the native Vulkan child window, so the engine's
    // own readback of the same frame is painted into its place.
    void worldWindowShot(const QString& name) {
        poseAt_ = 0;
        if (worldOpen_) refreshWorldPanels();
        QPixmap shot = grab();
        QPainter p(&shot);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(QRect(container_->mapTo(this, QPoint()), container_->size()), wt_->view);
        p.end();
        const auto path = QString::fromStdString((captures_ / (name.toStdString() + ".png")).string());
        if (!shot.save(path)) throw std::runtime_error("M8 editor: cannot save window grab");
        wt_->windows[name] = QJsonArray{width(), height()};
    }

    void worldPanelShot(const char* name) { // the whole scrolled column
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        for (auto area : worldPanel_->findChildren<QScrollArea*>())
            if (!area->widget()->grab().save(QString::fromStdString((captures_ / (std::string(name) + ".png")).string()))) throw std::runtime_error("M8 editor: cannot save the panel grab");
    }

    void buildWorldTest() {
        wt_ = std::make_unique<WorldTest>();
        wt_->total.start();
        wt_->step.start();
        std::filesystem::create_directories(captures_);
        auto add = [this](const char* name, std::function<bool()> run) { wt_->steps.push_back({name, std::move(run)}); };
        auto map = worldStream_->map();

        add("cook", [this] {
            (void)session_->lookdev.camera_get(session_->engine, &sceneCamera_);
            wt_->report["scene_x"] = static_cast<double>(sceneCamera_.position.x);
            for (const auto& old : QDir(QString::fromStdString(captures_.string())).entryList({"*.overrides.json*"})) QFile::remove(QDir(QString::fromStdString(captures_.string())).filePath(old));
            workspaces_->setCurrent(WorldEdit);
            worldExpect(!worldControl<QPushButton>("Close world")->isEnabled(), "close is disabled without a world");
            worldClick("Cook world");
            worldExpect(!worldControl<QPushButton>("Cook world")->isEnabled(), "controls are locked while cooking");
            worldWindowShot("window_cooking");
            return true;
        });
        add("open", [this] {
            if (!worldOpen_) return false;
            worldExpect(cooked_.nodes > 1000 && cooked_.volume_nodes > 0, "cook reported nodes");
            return true;
        });
        for (std::uint32_t i = 0; i < SAGE2_BIOME_COUNT; ++i) {
            const QString name = worldStations[i].name;
            add("visit", [this, name] { worldClick("Teleport to " + name); return true; });
            add("settle", [this] { return worldSettled(20); });
            add("biome", [this, name, i] {
                if (!worldShot("editor_" + name.toLower())) return false;
                const auto s = worldSample(worldStations[i].x, worldStations[i].z);
                worldExpect(s.dominant_biome == i, "each station lies in its biome");
                wt_->biomes[name] = QJsonObject{{"dominant", static_cast<int>(s.dominant_biome)}, {"weight", static_cast<double>(s.biome_weights[i])},
                    {"ground_m", s.height}, {"drawn_nodes", static_cast<int>(worldStats_.drawn_nodes)}, {"resident_pages", static_cast<int>(worldStats_.resident_pages)}};
                return true;
            });
        }

        add("64-bit camera", [this] {
            auto field = worldControl<QDoubleSpinBox>("Camera x");
            field->setValue(10234.125);
            Sage2WorldPosition eye{}; Sage2Camera lens{};
            worldExpect(worldPose(eye, lens) && eye.x == 10234.125, "position field moves the 64-bit camera");
            stayAboveGround_ = false;
            // A float cannot represent these steps at all: its spacing at 10 km is about 1 mm.
            lens.yaw_deg = 90.0f; lens.pitch_deg = 0.0f;
            setWorldPose(eye, lens);
            wt_->x = eye.x;
            for (int i = 0; i < 1000; ++i) moveWorldCamera(1e-4, 0.0, 0.0);
            return true;
        });
        add("no jitter", [this] {
            Sage2WorldPosition eye{}; Sage2Camera lens{};
            worldExpect(worldPose(eye, lens), "camera pose");
            const double error = std::abs(eye.x - (wt_->x + 0.1));
            wt_->report["camera_step_error_m"] = error;
            worldExpect(error < 1e-7, "0.1 mm camera steps survive drawing at 10 km");
            stayAboveGround_ = true;
            return true;
        });
        add("fly", [this] {
            if (!wt_->frames++) {
                Sage2WorldPosition eye{}; Sage2Camera lens{};
                (void)worldPose(eye, lens);
                wt_->x = eye.x;
                worldPress(viewport_, {60, 60}, Qt::RightButton, true, false);
                QKeyEvent down(QEvent::KeyPress, Qt::Key_W, Qt::NoModifier);
                QCoreApplication::sendEvent(viewport_, &down);
            }
            if (wt_->frames < 8) return false;
            QKeyEvent up(QEvent::KeyRelease, Qt::Key_W, Qt::NoModifier);
            QCoreApplication::sendEvent(viewport_, &up);
            worldPress(viewport_, {60, 60}, Qt::RightButton, false, true);
            Sage2WorldPosition eye{}; Sage2Camera lens{};
            (void)worldPose(eye, lens);
            worldExpect(eye.x > wt_->x + 0.5 && flyKeys_.isEmpty(), "right mouse and W fly the camera");
            return true;
        });

        add("map teleport", [this, map] {
            map->fit();
            worldStream_->setClick(WorldMap::Click::Teleport);
            worldPress(map, map->toWidget(3000, 400), Qt::LeftButton);
            Sage2WorldPosition eye{}; Sage2Camera lens{};
            (void)worldPose(eye, lens);
            const double tolerance = 1.5 / map->zoom();
            worldExpect(std::abs(eye.x - 3000) < tolerance && std::abs(eye.z - 400) < tolerance, "map click teleports");
            const double before = map->zoom();
            const QPointF p = map->toWidget(3000, 400);
            QWheelEvent wheel(p, map->mapToGlobal(p), {}, {0, 480}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(map, &wheel);
            worldExpect(map->zoom() > before * 1.5 && (map->toWidget(3000, 400) - p).manhattanLength() < 0.5, "wheel zooms about the cursor");
            map->fit();
            return true;
        });
        add("map focus", [this, map] {
            worldStream_->setClick(WorldMap::Click::Focus);
            worldPress(map, map->toWidget(7500, 0), Qt::LeftButton);
            worldStream_->setClick(WorldMap::Click::Teleport);
            return foci_.size() == 1;
        });
        add("settle", [this] { return worldSettled(); });
        add("focus streams", [this] {
            session_->check(session_->world.stats_get(session_->engine, &worldStats_), "M8 Qt stats");
            worldExpect(worldStats_.foci == 2, "extra focus reached the engine");
            std::uint32_t extra = 0;
            auto count = static_cast<std::uint32_t>(worldNodes_.size());
            session_->check(session_->world.nodes_snapshot(session_->engine, worldNodes_.data(), count, &count), "M8 Qt nodes");
            for (const auto& n : worldNodes_) extra += n.state >= 2 && n.foci_mask == 2;
            wt_->report["nodes_for_extra_focus"] = static_cast<int>(extra);
            worldExpect(extra > 0, "extra focus keeps nodes of its own");
            return true;
        });

        // Overrides: applied through the panel, undone, redone, removed.
        add("aim", [this] { lookAtWorld(3080, 160, 40); return true; });
        add("settle", [this] { return worldSettled(); });
        add("raise", [this] {
            wt_->generated = worldStats_.nodes_generated;
            worldControl<QDoubleSpinBox>("Brush radius")->setValue(40);
            worldControl<QDoubleSpinBox>("Brush strength")->setValue(18);
            const auto at = worldRay(0.5, 0.5, 1.0);
            worldExpect(at.has_value(), "the view centre finds terrain");
            wt_->x = at->x; wt_->y = at->z;
            wt_->height = worldSample(at->x, at->z).height;
            worldExpect(std::abs(at->x - 3080) < 2 && std::abs(at->z - 160) < 6, "the target matches where the camera looks");
            worldClick("Apply brush");
            worldExpect(worldSample(wt_->x, wt_->y).height > wt_->height + 9 && worldLayerSize() == 1, "raise lifts the terrain");
            undo_.undo();
            worldExpect(worldSample(wt_->x, wt_->y).height == wt_->height && worldLayerSize() == 0, "undo restores the exact height");
            undo_.redo();
            worldExpect(worldSample(wt_->x, wt_->y).height > wt_->height + 9, "redo raises it again");
            return true;
        });
        add("settle", [this] { return worldSettled(20); });
        add("raised view", [this] {
            if (!worldShot("editor_raised")) return false;
            session_->check(session_->world.stats_get(session_->engine, &worldStats_), "M8 Qt stats");
            worldExpect(worldStats_.nodes_generated > wt_->generated, "overrides rebuild nodes from the generator");
            return true;
        });
        add("flatten", [this] {
            const double raised = worldSample(wt_->x, wt_->y).height;
            worldClick("Flatten brush");
            const Sage2WorldPosition at{wt_->x + 30, worldSample(wt_->x + 30, wt_->y).height, wt_->y};
            applyWorldBrush(at);
            const double level = worldSample(wt_->x + 30, wt_->y).height;
            worldExpect(std::abs(level - at.y) < 0.6 && worldLayerSize() == 2, "flatten levels to the height at its target");
            // Removing the older raise and undoing that must also restore the order.
            const double both = worldSample(wt_->x + 15, wt_->y).height;
            const auto first = worldLayers_[worldFile_].front().view.key;
            removeWorldOverride(first);
            worldExpect(worldLayerSize() == 1 && worldSample(wt_->x, wt_->y).height != raised, "an override can be removed from the middle");
            undo_.undo();
            worldExpect(worldLayers_[worldFile_].front().view.key == first && worldSample(wt_->x + 15, wt_->y).height == both, "undoing a removal keeps the override order");
            clearWorldOverrides();
            worldExpect(worldLayerSize() == 0 && worldSample(wt_->x, wt_->y).height == wt_->height, "clear all restores the cooked terrain");
            return true;
        });
        add("settle", [this] { return worldSettled(); });
        add("clear foliage", [this] {
            session_->check(session_->world.stats_get(session_->engine, &worldStats_), "M8 Qt stats");
            wt_->foliage = worldStats_.foliage_instances;
            worldClick("Clear brush");
            worldClick("Apply brush");
            return true;
        });
        add("settle", [this] { return worldSettled(); });
        add("plant foliage", [this] {
            session_->check(session_->world.stats_get(session_->engine, &worldStats_), "M8 Qt stats");
            wt_->report["foliage_before"] = static_cast<int>(wt_->foliage);
            wt_->report["foliage_cleared"] = static_cast<int>(worldStats_.foliage_instances);
            worldExpect(worldStats_.foliage_instances < wt_->foliage, "clearing removes foliage");
            wt_->foliage = worldStats_.foliage_instances;
            undo_.undo();
            worldClick("Plant brush");
            worldControl<QDoubleSpinBox>("Brush strength")->setValue(100);
            worldClick("Apply brush");
            return true;
        });
        add("settle", [this] { return worldSettled(); });
        add("paint biome", [this] {
            session_->check(session_->world.stats_get(session_->engine, &worldStats_), "M8 Qt stats");
            wt_->report["foliage_planted"] = static_cast<int>(worldStats_.foliage_instances);
            worldExpect(worldStats_.foliage_instances > static_cast<std::uint32_t>(wt_->report["foliage_before"].toInt()), "planting adds foliage");
            worldClick("Flatten brush");
            worldPanelShot("world_panel_flatten");
            worldClick("Paint brush");
            worldPanelShot("world_panel_paint");
            worldControl<QComboBox>("Brush biome")->setCurrentIndex(SAGE2_BIOME_MOUNTAIN);
            const float before = worldSample(wt_->x, wt_->y).biome_weights[SAGE2_BIOME_MOUNTAIN];
            worldClick("Apply brush");
            worldExpect(worldSample(wt_->x, wt_->y).biome_weights[SAGE2_BIOME_MOUNTAIN] > before + 0.3f, "painting blends towards the biome");
            return true;
        });
        add("click brush", [this, map] {
            worldClick("Raise brush");
            const auto n = worldLayerSize();
            worldClick("Paint on click");
            worldExpect(brushArmed_, "paint on click arms the brush");
            worldPress(viewport_, {viewport_->width() * 0.5, viewport_->height() * 0.7}, Qt::LeftButton);
            worldExpect(worldLayerSize() == n + 1, "a viewport click applies the armed brush");
            worldPress(map, map->toWidget(3300, -500), Qt::LeftButton);
            worldExpect(worldLayerSize() == n + 2, "a map click applies the armed brush");
            worldClick("Paint on click");
            worldExpect(!brushArmed_, "the brush disarms");
            wt_->report["overrides_live"] = static_cast<int>(worldLayerSize());
            return true;
        });
        add("settings", [this] {
            const auto before = worldSettings_.value_or(worldDefaults_);
            worldControl<QDoubleSpinBox>("Detail")->setValue(1.25);
            worldControl<QCheckBox>("Long-range terrain shadows")->click();
            Sage2WorldSettings s{};
            session_->check(session_->world.settings_get(session_->engine, &s), "M8 Qt settings");
            worldExpect(s.detail == 1.25f && s.terrain_sun_shadows != before.terrain_sun_shadows, "settings reach the engine");
            worldPanel_->resetSettings();
            session_->check(session_->world.settings_get(session_->engine, &s), "M8 Qt settings");
            worldExpect(!std::memcmp(&s, &worldDefaults_, sizeof s), "settings reset to defaults");
            worldClick("Ray-traced lighting");
            Sage2LightingSettings ls{};
            session_->check(session_->lighting.settings_get(session_->engine, &ls), "M8 Qt lighting");
            worldExpect(ls.rt_enabled == 1u, "the RT switch reaches the renderer");
            return true;
        });
        add("settle", [this] { return worldSettled(20) && worldStream_->map()->backdropReady(); });
        add("window 1440x900", [this] {
            if (!worldShot("editor_overrides")) return false;
            worldWindowShot("window_1440x900");
            worldPanelShot("world_panel");
            worldClick("Ray-traced lighting");
            resize(1120, 720);
            wt_->frames = 0;
            return true;
        });
        add("resized", [this] { return ++wt_->frames > 10 && worldSettled(20); });
        add("window 1120x720", [this] {
            if (!worldShot("editor_small")) return false;
            worldWindowShot("window_1120x720");
            return true;
        });

        // ReShade FX through the panel, over the streamed world.
        add("effects", [this] {
            resize(1440, 900);
            Sage2FxStats st{};
            if (session_->fx.stats(session_->engine, &st) == SAGE2_GRAPHICS_UNSUPPORTED) { wt_->report["effects"] = "unsupported"; return true; }
            showEffects(true);
            for (const char* file : {"SAGE_Clarity.fx", "SAGE_Bloom.fx", "SAGE_Grade.fx"}) worldExpect(loadEffect(fxDirectory() + "/" + file), "bundled effects compile in the editor");
            worldExpect(loadEffect(fxDirectory() + "/missing.fx") == false, "a missing effect is reported");
            fxPanel_->setMessage({}, false);
            wt_->report["effects"] = "tested";
            wt_->frames = 0;
            return true;
        });
        add("effects settle", [this] { return ++wt_->frames > 30 && worldSettled(20); });
        add("effects window", [this] {
            if (wt_->report["effects"] == "unsupported") return true;
            if (!worldShot("editor_effects")) return false;
            Sage2FxStats st{};
            session_->check(session_->fx.stats(session_->engine, &st), "M8 Qt effect stats");
            worldExpect(st.enabled_techniques >= 3 && st.passes >= 3 && !st.failed_effects, "added effects run");
            worldWindowShot("window_effects");
            if (!fxPanel_->findChild<QScrollArea*>()->widget()->grab().save(QString::fromStdString((captures_ / "effects_panel.png").string()))) throw std::runtime_error("M8 editor: cannot save the panel grab");
            const auto effect = fxPanel_->currentEffect();
            const auto uniform = [this, effect] {
                std::uint32_t index{}; Sage2FxValue v{};
                session_->check(session_->fx.uniform_find(session_->engine, effect, utf8("Saturation"), &index), "M8 Qt uniform");
                session_->check(session_->fx.uniform_get(session_->engine, effect, index, 0, 1, &v), "M8 Qt uniform");
                return v.as_float[0];
            };
            worldControl<QDoubleSpinBox>("Saturation")->setValue(0.0);
            worldExpect(uniform() == 0.0f, "a panel slider reaches the effect");
            worldClick("Reset Saturation");
            worldExpect(uniform() == 1.0f, "a parameter resets to its default");
            auto all = worldControl<QTreeWidget>("Techniques");
            const auto last = all->topLevelItem(all->topLevelItemCount() - 1)->text(0);
            all->setCurrentItem(all->topLevelItem(all->topLevelItemCount() - 1));
            worldClick("Run this technique earlier");
            worldExpect(all->topLevelItem(all->topLevelItemCount() - 2)->text(0) == last, "techniques can be reordered");
            all->topLevelItem(0)->setCheckState(0, Qt::Unchecked);
            std::array<Sage2FxTechniqueInfo, 16> now{};
            std::uint32_t count{};
            session_->check(session_->fx.techniques(session_->engine, now.data(), static_cast<std::uint32_t>(now.size()), &count), "M8 Qt techniques");
            worldExpect(!now[0].enabled && now[1].enabled, "a technique can be switched off");
            while (fxPanel_->currentEffect()) worldClick("Unload this effect");
            session_->check(session_->fx.stats(session_->engine, &st), "M8 Qt effect stats");
            worldExpect(!st.effects, "effects can be unloaded");
            showEffects(false);
            return true;
        });

        // Closing gives the scene back; reopening finds the overrides again.
        add("close", [this] {
            const auto pagesBudget = worldStats_.page_budget;
            session_->check(session_->world.stats_get(session_->engine, &worldStats_), "M8 Qt stats");
            worldExpect(worldStats_.resident_pages <= pagesBudget && worldStats_.decode_failures == 0, "residency stays inside the budget");
            // Statistics restart with every open, so keep those of the long session.
            wt_->report["streaming"] = worldStatsJson(worldStats_);
            wt_->height = worldSample(wt_->x, wt_->y).height;
            worldClick("Close world");
            Sage2Camera cam{}; Sage2RenderSettings rs{};
            session_->check(session_->lookdev.camera_get(session_->engine, &cam), "M8 Qt scene camera");
            session_->check(session_->lookdev.settings_get(session_->engine, &rs), "M8 Qt scene settings");
            worldExpect(!worldOpen_ && static_cast<double>(cam.position.x) == wt_->report["scene_x"].toDouble() && rs.render_mode == sceneRenderMode_, "closing restores the scene camera and renderer");
            const float before = cam.position.x;
            viewportWheel(120.0f);
            session_->check(session_->lookdev.camera_get(session_->engine, &cam), "M8 Qt scene camera");
            const bool moved = cam.position.x != before || cam.position.z != sceneCamera_.position.z;
            worldExpect(moved, "the scene camera still answers the wheel");
            wt_->frames = 0;
            return true;
        });
        add("scene frames", [this] { return ++wt_->frames > 6; });
        add("scene capture", [this] { return worldShot("editor_scene_after"); });
        add("reopen", [this] {
            const auto n = worldLayers_.cbegin().value().size();
            const auto layerFile = worldLayers_.cbegin().key();
            worldExpect(n > 0 && QFile::exists(worldLayerPath(layerFile)), "the override layer is saved beside the world");
            worldLayers_.clear(); // as after a restart: only the saved layer is left
            undo_.clear();
            worldClick("Open world");
            worldExpect(worldOpen_ && worldLayerSize() == n && worldSample(wt_->x, wt_->y).height == wt_->height, "reopening layers the overrides again");
            return true;
        });
        add("settle", [this] { return worldSettled(); });
        // Entities in the world: placed on the ground 7.5 km out, clicked, dragged by a handle and undone, all in 64 bits.
        add("entity", [this] {
            worldClick("Teleport to City");
            wt_->frames = 0;
            return true;
        });
        add("entity settle", [this] { return worldSettled(30); });
        add("entity drag", [this] {
            Sage2WorldPosition eye{}; Sage2Camera lens{};
            worldExpect(worldPose(eye, lens), "the world camera is readable");
            lens.pitch_deg = -14.0f;
            setWorldPose(eye, lens);
            const auto place = placement();
            addEntity(true);
            Pose start = cached(selected_)->transform;
            worldExpect(selected_ && place && start.position.x == place->x && start.position.z == place->z, "a new entity lands where the view looks");
            Sage2AssetHandle sphere{};
            session_->check(session_->lookdev.create_primitive_mesh(session_->engine, 0x4D385445535401ULL, SAGE2_PRIMITIVE_SPHERE, &sphere), "M8 Qt sphere");
            auto look = cached(selected_)->renderable;
            look.mesh = sphere;
            applyRenderable(selected_, look);
            const auto ball = selected_;
            const float aspect = static_cast<float>(viewport_->width()) / static_cast<float>(std::max(1, viewport_->height()));
            const auto scan = [&](auto&& wanted, float& u, float& v) {
                for (v = 0.2f; v < 0.9f; v += 0.01f)
                    for (u = 0.2f; u < 0.8f; u += 0.01f) {
                        Sage2WorldPickResult hit{};
                        session_->check(session_->viewport.pick_ray_world(session_->engine, u, v, aspect, &hit), "M8 Qt pick");
                        if (wanted(hit)) return true;
                    }
                return false;
            };
            float u{}, v{};
            select(0);
            worldExpect(scan([&](const auto& h) { return h.hit == SAGE2_PICK_ENTITY && h.entity == ball; }, u, v), "the entity can be found by its pixels");
            viewportLeftPress(u, v, aspect);
            viewportLeftRelease();
            worldExpect(selected_ == ball && currentGizmoMode() == SAGE2_GIZMO_MODE_TRANSLATE, "a click selects it and shows the handles");
            worldExpect(scan([&](const auto& h) { return h.gizmo_axis == SAGE2_GIZMO_AXIS_X; }, u, v), "its X handle can be found by its pixels");
            viewportLeftPress(u, v, aspect);
            worldExpect(gizmoDragging(), "pressing the handle starts a drag");
            for (int i = 1; i <= 8; ++i) viewportMouseMoveNorm(u + 0.01f * static_cast<float>(i), v, aspect);
            viewportLeftRelease();
            const auto moved = cached(ball)->transform;
            Pose actual{};
            session_->check(session_->world.entity_transform_get(session_->engine, ball, &actual), "M8 Qt pose");
            worldExpect(same(actual, moved) && std::abs(moved.position.x - start.position.x) > 0.05, "the drag moved it");
            worldExpect(moved.position.y == start.position.y && moved.position.z == start.position.z, "only along the dragged axis, to the last bit");
            undo_.undo();
            session_->check(session_->world.entity_transform_get(session_->engine, ball, &actual), "M8 Qt pose");
            worldExpect(same(actual, start), "undo restores all 64 bits");
            undo_.redo();
            inspector_->positionField(1)->setValue(inspector_->positionField(1)->value() + 0.5);
            commitEdit();
            session_->check(session_->world.entity_transform_get(session_->engine, ball, &actual), "M8 Qt pose");
            worldExpect(actual.position.x == moved.position.x && actual.position.z == moved.position.z && actual.position.y > start.position.y + 0.49, "editing one field leaves the others exact");
            hoveredAxis_ = SAGE2_GIZMO_AXIS_NONE;
            syncViewportOverlay();
            wt_->frames = 0;
            return true;
        });
        add("entity frames", [this] { return ++wt_->frames > 40; });
        add("entity capture", [this] {
            if (!worldShot("editor_gizmo")) return false;
            // The red X handle is saturated far beyond anything in the city.
            int red = 0;
            for (int y = 0; y < wt_->view.height(); ++y)
                for (int x = 0; x < wt_->view.width(); ++x) { const QColor c = wt_->view.pixelColor(x, y); red += c.red() > 170 && c.green() < 90 && c.blue() < 100; }
            worldExpect(red > 40, "the gizmo is drawn over the streamed world");
            removeSelected();
            return true;
        });
        add("workspaces", [this] {
            for (int ws : {Layout, WorldEdit, LookDev, Layout, WorldEdit}) {
                workspaces_->setCurrent(ws);
                for (auto d : docks_)
                    if (d->isVisible() && !d->isFloating() && dockWidgetArea(d) == Qt::NoDockWidgetArea) throw std::runtime_error("M8 editor: a dock is left over from another workspace");
                worldExpect(worldPanel_->isVisible() == (ws == WorldEdit) && worldStream_->isVisible() == (ws == WorldEdit) && outliner_->isVisible() == (ws != WorldEdit),
                            "world docks belong to the World workspace");
            }
            return true;
        });
        add("resized", [this] { return ++wt_->frames > 4; });
        add("layout workspace", [this] {
            if (wt_->frames++ == 0) { workspaces_->setCurrent(Layout); wt_->view = {}; return false; }
            if (wt_->frames < 20 || !worldShot("editor_layout")) return false;
            worldWindowShot("window_layout");
            return true;
        });
        add("report", [this] { writeWorldReport(); return true; });
    }

    void writeWorldReport() {
        const auto info = session_->info();
        if (info.validation_errors || info.validation_warnings) throw std::runtime_error("M8 Qt Vulkan validation errors/warnings");
        Sage2WorldStats s{};
        session_->check(session_->world.stats_get(session_->engine, &s), "M8 Qt stats");
        auto num = [](auto v) { return static_cast<double>(v); };
        auto& r = wt_->report;
        r["device"] = info.device_name;
        r["frames"] = num(info.frames);
        r["validation_errors"] = num(info.validation_errors);
        r["validation_warnings"] = num(info.validation_warnings);
        r["cook"] = QJsonObject{{"nodes", num(cooked_.nodes)}, {"volume_nodes", num(cooked_.volume_nodes)}, {"triangles", num(cooked_.triangles)},
            {"file_bytes", num(cooked_.file_bytes)}, {"seconds", cooked_.seconds}};
        if (s.decode_failures) throw std::runtime_error("M8 editor: decode failures after reopening");
        r["ui"] = QJsonObject{{"refresh_ms_mean", worldUiFrames_ ? worldUiSumMs_ / num(worldUiFrames_) : 0.0}, {"refresh_ms_max", worldUiMaxMs_},
            {"map_paint_ms", worldStream_->map()->paintMs()}};
        r["biomes"] = wt_->biomes;
        r["windows"] = wt_->windows;
        r["checks"] = wt_->checks;
        r["seconds"] = num(wt_->total.elapsed()) * 1e-3;
        QFile file(QString::fromStdString((captures_ / "m8_editor_result.json").string()));
        if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(r).toJson()) < 0) throw std::runtime_error("M8 editor: cannot write the report");
    }
    static QJsonObject worldStatsJson(const Sage2WorldStats& s) {
        auto num = [](auto v) { return static_cast<double>(v); };
        return {{"main_ms_p50", num(s.main_ms_p50)}, {"main_ms_p95", num(s.main_ms_p95)}, {"main_ms_p99", num(s.main_ms_p99)}, {"main_ms_max", num(s.main_ms_max)},
            {"io_p50_ms", num(s.io_p50_ms)}, {"io_p95_ms", num(s.io_p95_ms)}, {"io_max_ms", num(s.io_max_ms)},
            {"resident_pages", num(s.resident_pages)}, {"peak_resident_pages", num(s.peak_resident_pages)}, {"page_budget", num(s.page_budget)},
            {"total_nodes", num(s.total_nodes)}, {"nodes_streamed_in", num(s.nodes_streamed_in)}, {"nodes_evicted", num(s.nodes_evicted)},
            {"nodes_generated", num(s.nodes_generated)}, {"budget_stalls", num(s.budget_stalls)}, {"coarse_fallback_frames", num(s.coarse_fallback_frames)},
            {"decode_failures", num(s.decode_failures)}, {"origin_rebases", num(s.origin_rebases)}, {"bytes_read", num(s.bytes_read)}};
    }

    // Returns true once the test has finished and closed the window.
    bool worldTestStep(const Sage2GraphicsFrame& frame) {
        if (!wt_) buildWorldTest();
        wt_->frame = frame;
        const auto& step = wt_->steps[wt_->at];
        if (step.run()) {
            std::printf("M8 step %-18s %6lld ms\n", step.name, static_cast<long long>(wt_->step.restart()));
            std::fflush(stdout);
            wt_->quiet = wt_->frames = 0;
            ++wt_->at;
        } else if (wt_->step.elapsed() > 90000) {
            throw std::runtime_error(std::string("M8 editor step timed out: ") + step.name);
        }
        if (wt_->at < wt_->steps.size()) return false;
        std::puts("PASS Qt M8 World panel (strictly via C11 Sage2WorldApi)");
        timer_.stop();
        close();
        QApplication::quit();
        return true;
    }
