// SPDX-License-Identifier: Zlib
// Altered SAGE2 port of raylib examples/shapes/shapes_pie_chart.c (914034f1880b).
// Example contributed by Gideon Serfontein (@GideonSerf) and reviewed by Ramon Santamaria (@raysan5)
// Copyright (c) 2025 Gideon Serfontein (@GideonSerf)
// Original license notice in ../../LICENSE.
#include "shapes.hpp"

using namespace sample;

struct Demo final : Example {
    Panel ui{{"Slices", 7, 1, 10, true},
             {"Values", 1},
             {"Percentages", 0},
             {"Donut", 0},
             {"Inner radius", 25, 5, 195}};
    std::array<float, 10> values{300, 100, 450, 350, 600, 380, 750};
    std::array<std::string, 10> labels;
    int edit = -1, slider = -1, hover = -1;
    Point origin{260, 225};
    Demo() {
        for (int j = 0; j < 10; j++)
            labels[j] = std::format("Slice {:02}", j + 1);
    }
    float total() const {
        float sum = 0;
        for (int j = 0; j < ui[0]; j++)
            sum += values[j];
        return sum;
    }
    float hole() const { return ui[3] ? ui[4] : 0; }
    int hit(Point p) const {
        auto v = p - origin;
        if (v.length() > 205 || v.length() < hole())
            return -1;
        float left = wrap(degrees(v)) / 360 * total();
        for (int j = 0; j < ui[0]; j++) {
            left -= values[j];
            if (left < 0)
                return j;
        }
        return -1;
    }
    static void removeLast(std::string &text) {
        if (text.empty())
            return;
        size_t pos = text.size() - 1;
        while (pos && (text[pos] & 0xc0) == 0x80)
            --pos;
        text.resize(pos);
    }
    void update(const Input &i) override {
        auto p = i.mouse;
        if (!ui[3] && i.clicked[1] && p.y >= 203)
            ui.active = -1;
        else
            ui.update(i);
        if (i.clicked[1]) {
            edit = slider = -1;
            if (p.x >= 559 && p.x < 786 && p.y >= 244 && p.y < 244 + 20 * ui[0]) {
                int row = int(p.y - 244) / 20;
                if (p.x < 653)
                    edit = row;
                else
                    slider = row;
            }
        }
        if (!i.buttons[1])
            slider = -1;
        if (slider >= 0)
            values[slider] = std::clamp((p.x - 655) * 8, 0.f, 1000.f);
        if (edit >= 0) {
            auto &label = labels[edit];
            if (i.pressed[SDL_SCANCODE_BACKSPACE])
                removeLast(label);
            if (label.size() + i.text.size() < 32)
                label += i.text;
            if (i.pressed[SDL_SCANCODE_RETURN])
                edit = -1;
        }
        controls.editing = edit >= 0;
        hover = hit(p);
    }
    void draw(Canvas &c) const override {
        ui.draw(c, "Pie chart");
        float sum = total(), start = 0;
        for (int j = 0; j < ui[0]; j++) {
            float y = 244 + 20 * j;
            Color col = hsv(j * 360 / ui[0], .75, .9);
            c.circle({546, y + 9}, 6, col);
            auto text = labels[j];
            while (!text.empty() && c.width(text, 13) > 84)
                removeLast(text);
            c.text({560, y + 1}, text, 13, j == edit ? gold : paper);
            c.rect({655, y + 5, 125, 9}, gray, 4);
            c.rect({655, y + 5, values[j] / 8, 9}, col, 4);
            if (!values[j])
                continue;
            float sweep = 360 * values[j] / sum;
            fill(c, sector(origin, hole(), 205 + 8 * (hover == j), start, start + sweep, 120), col);
            std::string label;
            if (ui[1])
                label = std::format("{:.1f}", values[j]);
            if (ui[2])
                label += std::format(" {:.0f}%", 100 * values[j] / sum);
            float r = ui[3] ? (205 + hole()) * .5f : 143;
            if (!label.empty() && sweep * rad * r > c.width(label, 15))
                c.text(origin + polar(start + sweep * .5f, r) - Point{0, 8}, label, 15, ink, true);
            start += sweep;
        }
        if (!sum)
            ring(c, origin, 205, 2, pale);
        if (hover >= 0)
            c.text({260, 3}, std::format("{}    {:.1f}", labels[hover], values[hover]), 15, ink, true);
    }
    void verify() override {
        require(hit({416, 225}) == 0 && total() == 2930, "slice weighting");
        step(click({555, 182}));
        require(hit(origin) == -1, "donut hole");
        step(click({595, 250}));
        Input i;
        i.text = "!";
        step(i);
        require(labels[0] == "Slice 01!", "label edit");
        i.text = "界";
        step(i);
        step(key(SDL_SCANCODE_BACKSPACE));
        require(labels[0] == "Slice 01!", "UTF-8 deletion");
        values.fill(0);
        require(hit({410, 225}) == -1, "zero total");
    }
};
int main(int argc, char **argv) {
    Demo demo;
    return run(argc, argv, "SAGE2 / shapes_pie_chart", demo);
}
