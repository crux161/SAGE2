// SPDX-License-Identifier: Apache-2.0
// Clean-room widget shorthands with the names community effects expect.
// Each expands to the ui_type annotation, e.g. uniform float X < __UNIFORM_SLIDER_FLOAT1 > = 0;
#pragma once

#define __UNIFORM_COMBO_BOOL1 ui_type = "combo";
#define __UNIFORM_COMBO_INT1 ui_type = "combo";

#define __UNIFORM_RADIO_BOOL1 ui_type = "radio";
#define __UNIFORM_RADIO_INT1 ui_type = "radio";

#define __UNIFORM_LIST_BOOL1 ui_type = "list";
#define __UNIFORM_LIST_INT1 ui_type = "list";

#define __UNIFORM_INPUT_INT1 ui_type = "input";
#define __UNIFORM_INPUT_INT2 ui_type = "input";
#define __UNIFORM_INPUT_INT3 ui_type = "input";
#define __UNIFORM_INPUT_INT4 ui_type = "input";
#define __UNIFORM_INPUT_FLOAT1 ui_type = "input";
#define __UNIFORM_INPUT_FLOAT2 ui_type = "input";
#define __UNIFORM_INPUT_FLOAT3 ui_type = "input";
#define __UNIFORM_INPUT_FLOAT4 ui_type = "input";

#define __UNIFORM_SLIDER_INT1 ui_type = "slider";
#define __UNIFORM_SLIDER_INT2 ui_type = "slider";
#define __UNIFORM_SLIDER_INT3 ui_type = "slider";
#define __UNIFORM_SLIDER_INT4 ui_type = "slider";
#define __UNIFORM_SLIDER_FLOAT1 ui_type = "slider";
#define __UNIFORM_SLIDER_FLOAT2 ui_type = "slider";
#define __UNIFORM_SLIDER_FLOAT3 ui_type = "slider";
#define __UNIFORM_SLIDER_FLOAT4 ui_type = "slider";

#define __UNIFORM_DRAG_INT1 ui_type = "drag";
#define __UNIFORM_DRAG_INT2 ui_type = "drag";
#define __UNIFORM_DRAG_INT3 ui_type = "drag";
#define __UNIFORM_DRAG_INT4 ui_type = "drag";
#define __UNIFORM_DRAG_FLOAT1 ui_type = "drag";
#define __UNIFORM_DRAG_FLOAT2 ui_type = "drag";
#define __UNIFORM_DRAG_FLOAT3 ui_type = "drag";
#define __UNIFORM_DRAG_FLOAT4 ui_type = "drag";

#define __UNIFORM_COLOR_FLOAT3 ui_type = "color";
#define __UNIFORM_COLOR_FLOAT4 ui_type = "color";
