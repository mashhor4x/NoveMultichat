#include <obs-module.h>
#include <graphics/graphics.h>
#include <util/dstr.h>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("cam-frame", "en-US")

MODULE_EXPORT const char *obs_module_description(void)
{
	return "Professional streamer-style camera frame source";
}

#define S_WIDTH "width"
#define S_HEIGHT "height"
#define S_COLOR1 "color1"
#define S_COLOR2 "color2"
#define S_SHAPE "shape"
#define S_BORDER "border_width"
#define S_RADIUS "radius"
#define S_GLOW "glow_size"
#define S_GLOW_STR "glow_strength"
#define S_ANIMATE "animate"
#define S_SPEED "speed"
#define S_NAME "label_text"
#define S_SOCIALS "socials"
#define S_ROTATE "rotate_secs"
#define S_BADGE_POS "badge_pos"
#define S_FONT_SIZE "font_size"

struct social_entry {
	char *text;
};

struct cam_frame {
	obs_source_t *source;

	gs_effect_t *effect;
	gs_eparam_t *p_size, *p_c1, *p_c2, *p_border, *p_radius;
	gs_eparam_t *p_glow, *p_glow_str, *p_shape, *p_time, *p_speed;
	gs_eparam_t *p_animate, *p_fill_color, *p_fill_radius;

	obs_source_t *label_src;
	obs_source_t *badge_src;

	uint32_t width, height;
	struct vec4 c1, c2;
	int shape;
	float border, radius, glow, glow_str, speed;
	bool animate;
	int badge_pos;
	int font_size;

	float time;
	float badge_timer;
	float rotate_secs;
	size_t badge_idx;
	DARRAY(struct social_entry) socials;
};

static const char *cam_frame_get_name(void *unused)
{
	UNUSED_PARAMETER(unused);
	return obs_module_text("CamFrame");
}

static obs_source_t *create_text_source(void)
{
	static const char *ids[] = {"text_gdiplus_v3", "text_gdiplus_v2",
				    "text_gdiplus", "text_ft2_source_v2",
				    "text_ft2_source"};
	for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
		obs_source_t *s =
			obs_source_create_private(ids[i], NULL, NULL);
		if (s)
			return s;
	}
	return NULL;
}

static void set_text(obs_source_t *src, const char *text, int size)
{
	if (!src)
		return;
	obs_data_t *st = obs_data_create();
	obs_data_t *font = obs_data_create();
	obs_data_set_string(font, "face", "Segoe UI");
	obs_data_set_int(font, "size", size);
	obs_data_set_int(font, "flags", OBS_FONT_BOLD);
	obs_data_set_obj(st, "font", font);
	obs_data_set_string(st, "text", text);
	obs_data_set_int(st, "color", 0xFFFFFFFF);
	obs_data_set_int(st, "color1", 0xFFFFFFFF);
	obs_data_set_int(st, "color2", 0xFFFFFFFF);
	obs_data_set_bool(st, "outline", false);
	obs_source_update(src, st);
	obs_data_release(font);
	obs_data_release(st);
}

static void free_socials(struct cam_frame *cf)
{
	for (size_t i = 0; i < cf->socials.num; i++)
		bfree(cf->socials.array[i].text);
	da_free(cf->socials);
	da_init(cf->socials);
}

static void pretty_social(struct dstr *out, const char *raw)
{
	const char *colon = strchr(raw, ':');
	if (!colon) {
		dstr_copy(out, raw);
		return;
	}
	struct dstr plat = {0};
	dstr_ncopy(&plat, raw, (size_t)(colon - raw));
	for (char *c = plat.array; c && *c; c++) {
		if (c == plat.array && *c >= 'a' && *c <= 'z')
			*c = *c - 'a' + 'A';
	}
	dstr_printf(out, "%s  %s", plat.array ? plat.array : "",
		    colon + 1);
	dstr_free(&plat);
}

static void cam_frame_update(void *data, obs_data_t *settings)
{
	struct cam_frame *cf = data;

	cf->width = (uint32_t)obs_data_get_int(settings, S_WIDTH);
	cf->height = (uint32_t)obs_data_get_int(settings, S_HEIGHT);
	vec4_from_rgba(&cf->c1,
		       (uint32_t)obs_data_get_int(settings, S_COLOR1));
	vec4_from_rgba(&cf->c2,
		       (uint32_t)obs_data_get_int(settings, S_COLOR2));
	cf->shape = (int)obs_data_get_int(settings, S_SHAPE);
	cf->border = (float)obs_data_get_double(settings, S_BORDER);
	cf->radius = (float)obs_data_get_double(settings, S_RADIUS);
	cf->glow = (float)obs_data_get_double(settings, S_GLOW);
	cf->glow_str = (float)obs_data_get_double(settings, S_GLOW_STR);
	cf->animate = obs_data_get_bool(settings, S_ANIMATE);
	cf->speed = (float)obs_data_get_double(settings, S_SPEED);
	cf->rotate_secs = (float)obs_data_get_double(settings, S_ROTATE);
	if (cf->rotate_secs < 2.0f)
		cf->rotate_secs = 2.0f;
	cf->badge_pos = (int)obs_data_get_int(settings, S_BADGE_POS);
	cf->font_size = (int)obs_data_get_int(settings, S_FONT_SIZE);

	const char *label = obs_data_get_string(settings, S_NAME);
	if (label && *label) {
		if (!cf->label_src)
			cf->label_src = create_text_source();
		set_text(cf->label_src, label, cf->font_size);
	} else if (cf->label_src) {
		obs_source_release(cf->label_src);
		cf->label_src = NULL;
	}

	free_socials(cf);
	obs_data_array_t *arr = obs_data_get_array(settings, S_SOCIALS);
	size_t n = obs_data_array_count(arr);
	for (size_t i = 0; i < n; i++) {
		obs_data_t *item = obs_data_array_item(arr, i);
		const char *v = obs_data_get_string(item, "value");
		if (v && *v) {
			struct social_entry e;
			e.text = bstrdup(v);
			da_push_back(cf->socials, &e);
		}
		obs_data_release(item);
	}
	obs_data_array_release(arr);

	if (cf->socials.num) {
		if (!cf->badge_src)
			cf->badge_src = create_text_source();
		cf->badge_idx = 0;
		cf->badge_timer = 0.0f;
		struct dstr pretty = {0};
		pretty_social(&pretty, cf->socials.array[0].text);
		set_text(cf->badge_src, pretty.array, cf->font_size);
		dstr_free(&pretty);
	} else if (cf->badge_src) {
		obs_source_release(cf->badge_src);
		cf->badge_src = NULL;
	}
}

static void *cam_frame_create(obs_data_t *settings, obs_source_t *source)
{
	struct cam_frame *cf = bzalloc(sizeof(struct cam_frame));
	cf->source = source;
	da_init(cf->socials);

	char *path = obs_module_file("cam_frame.effect");
	obs_enter_graphics();
	cf->effect = gs_effect_create_from_file(path, NULL);
	obs_leave_graphics();
	bfree(path);

	if (!cf->effect) {
		blog(LOG_ERROR, "[cam-frame] failed to load effect");
		bfree(cf);
		return NULL;
	}

	cf->p_size = gs_effect_get_param_by_name(cf->effect, "size");
	cf->p_c1 = gs_effect_get_param_by_name(cf->effect, "color1");
	cf->p_c2 = gs_effect_get_param_by_name(cf->effect, "color2");
	cf->p_border = gs_effect_get_param_by_name(cf->effect, "border_width");
	cf->p_radius = gs_effect_get_param_by_name(cf->effect, "radius");
	cf->p_glow = gs_effect_get_param_by_name(cf->effect, "glow_size");
	cf->p_glow_str =
		gs_effect_get_param_by_name(cf->effect, "glow_strength");
	cf->p_shape = gs_effect_get_param_by_name(cf->effect, "shape");
	cf->p_time = gs_effect_get_param_by_name(cf->effect, "time");
	cf->p_speed = gs_effect_get_param_by_name(cf->effect, "speed");
	cf->p_animate = gs_effect_get_param_by_name(cf->effect, "animate");
	cf->p_fill_color =
		gs_effect_get_param_by_name(cf->effect, "fill_color");
	cf->p_fill_radius =
		gs_effect_get_param_by_name(cf->effect, "fill_radius");

	cam_frame_update(cf, settings);
	return cf;
}

static void cam_frame_destroy(void *data)
{
	struct cam_frame *cf = data;
	if (cf->label_src)
		obs_source_release(cf->label_src);
	if (cf->badge_src)
		obs_source_release(cf->badge_src);
	free_socials(cf);
	da_free(cf->socials);
	obs_enter_graphics();
	gs_effect_destroy(cf->effect);
	obs_leave_graphics();
	bfree(cf);
}

static void cam_frame_tick(void *data, float seconds)
{
	struct cam_frame *cf = data;
	cf->time += seconds;

	if (cf->badge_src && cf->socials.num > 1) {
		cf->badge_timer += seconds;
		if (cf->badge_timer >= cf->rotate_secs) {
			cf->badge_timer = 0.0f;
			cf->badge_idx = (cf->badge_idx + 1) % cf->socials.num;
			struct dstr pretty = {0};
			pretty_social(&pretty,
				      cf->socials.array[cf->badge_idx].text);
			set_text(cf->badge_src, pretty.array, cf->font_size);
			dstr_free(&pretty);
		}
	}
}

static void set_common_params(struct cam_frame *cf, float w, float h)
{
	struct vec2 sz;
	vec2_set(&sz, w, h);
	gs_effect_set_vec2(cf->p_size, &sz);
	gs_effect_set_vec4(cf->p_c1, &cf->c1);
	gs_effect_set_vec4(cf->p_c2, &cf->c2);
	gs_effect_set_float(cf->p_time, cf->time);
	gs_effect_set_float(cf->p_speed, cf->speed);
	gs_effect_set_int(cf->p_animate, cf->animate ? 1 : 0);
}

static void draw_quad(struct cam_frame *cf, const char *tech, float w, float h)
{
	while (gs_effect_loop(cf->effect, tech))
		gs_draw_sprite(NULL, 0, (uint32_t)w, (uint32_t)h);
}

static void cam_frame_render(void *data, gs_effect_t *unused)
{
	UNUSED_PARAMETER(unused);
	struct cam_frame *cf = data;
	if (!cf->effect)
		return;

	const float w = (float)cf->width;
	const float h = (float)cf->height;

	const bool prev_srgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA);

	/* main frame */
	set_common_params(cf, w, h);
	gs_effect_set_float(cf->p_border, cf->border);
	gs_effect_set_float(cf->p_radius, cf->radius);
	gs_effect_set_float(cf->p_glow, cf->glow);
	gs_effect_set_float(cf->p_glow_str, cf->glow_str);
	gs_effect_set_int(cf->p_shape, cf->shape);
	draw_quad(cf, "Frame", w, h);

	/* name label (top center) */
	if (cf->label_src) {
		float tw = (float)obs_source_get_width(cf->label_src);
		float th = (float)obs_source_get_height(cf->label_src);
		if (tw > 0.0f && th > 0.0f) {
			float pad_x = th * 0.6f;
			float pad_y = th * 0.15f;
			float bw = tw + pad_x * 2.0f;
			float bh = th + pad_y * 2.0f;
			float bx = (w - bw) * 0.5f;
			float by = cf->glow * 0.5f;

			struct vec4 bg;
			vec4_set(&bg, 0.05f, 0.05f, 0.08f, 0.88f);

			gs_matrix_push();
			gs_matrix_translate3f(bx, by, 0.0f);
			set_common_params(cf, bw, bh);
			gs_effect_set_vec4(cf->p_fill_color, &bg);
			gs_effect_set_float(cf->p_fill_radius, bh * 0.5f);
			draw_quad(cf, "Fill", bw, bh);
			gs_matrix_pop();

			gs_matrix_push();
			gs_matrix_translate3f(bx + pad_x, by + pad_y, 0.0f);
			obs_source_video_render(cf->label_src);
			gs_matrix_pop();
		}
	}

	/* social badge */
	if (cf->badge_src) {
		float tw = (float)obs_source_get_width(cf->badge_src);
		float th = (float)obs_source_get_height(cf->badge_src);
		if (tw > 0.0f && th > 0.0f) {
			float pad_x = th * 0.6f;
			float pad_y = th * 0.2f;
			float bw = tw + pad_x * 2.0f;
			float bh = th + pad_y * 2.0f;
			float margin = cf->glow + cf->border + 10.0f;

			float bx, by;
			switch (cf->badge_pos) {
			case 1: /* bottom right */
				bx = w - bw - margin;
				by = h - bh - margin;
				break;
			case 2: /* bottom center */
				bx = (w - bw) * 0.5f;
				by = h - bh - margin;
				break;
			case 3: /* top left */
				bx = margin;
				by = margin;
				break;
			case 4: /* top right */
				bx = w - bw - margin;
				by = margin;
				break;
			default: /* bottom left */
				bx = margin;
				by = h - bh - margin;
				break;
			}

			struct vec4 bg;
			vec4_set(&bg, 0.05f, 0.05f, 0.08f, 0.88f);

			gs_matrix_push();
			gs_matrix_translate3f(bx, by, 0.0f);
			set_common_params(cf, bw, bh);
			gs_effect_set_vec4(cf->p_fill_color, &bg);
			gs_effect_set_float(cf->p_fill_radius, bh * 0.5f);
			draw_quad(cf, "Fill", bw, bh);
			gs_matrix_pop();

			gs_matrix_push();
			gs_matrix_translate3f(bx + pad_x, by + pad_y, 0.0f);
			obs_source_video_render(cf->badge_src);
			gs_matrix_pop();
		}
	}

	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(prev_srgb);
}

static uint32_t cam_frame_width(void *data)
{
	return ((struct cam_frame *)data)->width;
}

static uint32_t cam_frame_height(void *data)
{
	return ((struct cam_frame *)data)->height;
}

static void cam_frame_defaults(obs_data_t *settings)
{
	obs_data_set_default_int(settings, S_WIDTH, 800);
	obs_data_set_default_int(settings, S_HEIGHT, 450);
	obs_data_set_default_int(settings, S_COLOR1, 0xFFFF4691); /* ABGR */
	obs_data_set_default_int(settings, S_COLOR2, 0xFFFFE500);
	obs_data_set_default_int(settings, S_SHAPE, 0);
	obs_data_set_default_double(settings, S_BORDER, 6.0);
	obs_data_set_default_double(settings, S_RADIUS, 24.0);
	obs_data_set_default_double(settings, S_GLOW, 14.0);
	obs_data_set_default_double(settings, S_GLOW_STR, 0.6);
	obs_data_set_default_bool(settings, S_ANIMATE, true);
	obs_data_set_default_double(settings, S_SPEED, 0.15);
	obs_data_set_default_double(settings, S_ROTATE, 6.0);
	obs_data_set_default_int(settings, S_BADGE_POS, 0);
	obs_data_set_default_int(settings, S_FONT_SIZE, 28);
}

static obs_properties_t *cam_frame_properties(void *data)
{
	UNUSED_PARAMETER(data);
	obs_properties_t *props = obs_properties_create();

	obs_properties_add_int(props, S_WIDTH, obs_module_text("Width"), 64,
			       4096, 2);
	obs_properties_add_int(props, S_HEIGHT, obs_module_text("Height"), 64,
			       4096, 2);
	obs_properties_add_color(props, S_COLOR1, obs_module_text("Color1"));
	obs_properties_add_color(props, S_COLOR2, obs_module_text("Color2"));

	obs_property_t *shape = obs_properties_add_list(
		props, S_SHAPE, obs_module_text("Shape"), OBS_COMBO_TYPE_LIST,
		OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(shape, obs_module_text("Shape.Rounded"), 0);
	obs_property_list_add_int(shape, obs_module_text("Shape.Sharp"), 1);
	obs_property_list_add_int(shape, obs_module_text("Shape.Circle"), 2);
	obs_property_list_add_int(shape, obs_module_text("Shape.Pill"), 3);
	obs_property_list_add_int(shape, obs_module_text("Shape.Bevel"), 4);
	obs_property_list_add_int(shape, obs_module_text("Shape.Hex"), 5);

	obs_properties_add_float_slider(props, S_BORDER,
					obs_module_text("BorderWidth"), 1.0,
					40.0, 1.0);
	obs_properties_add_float_slider(props, S_RADIUS,
					obs_module_text("CornerRadius"), 0.0,
					200.0, 1.0);
	obs_properties_add_float_slider(props, S_GLOW,
					obs_module_text("GlowSize"), 0.0, 60.0,
					1.0);
	obs_properties_add_float_slider(props, S_GLOW_STR,
					obs_module_text("GlowStrength"), 0.0,
					1.0, 0.05);
	obs_properties_add_bool(props, S_ANIMATE,
				obs_module_text("AnimateGradient"));
	obs_properties_add_float_slider(props, S_SPEED,
					obs_module_text("AnimSpeed"), 0.02,
					1.0, 0.02);

	obs_properties_add_text(props, S_NAME, obs_module_text("LabelText"),
				OBS_TEXT_DEFAULT);
	obs_properties_add_int(props, S_FONT_SIZE,
			       obs_module_text("FontSize"), 10, 96, 1);

	obs_properties_add_editable_list(
		props, S_SOCIALS, obs_module_text("Socials"),
		OBS_EDITABLE_LIST_TYPE_STRINGS, NULL, NULL);

	obs_property_t *pos = obs_properties_add_list(
		props, S_BADGE_POS, obs_module_text("BadgePos"),
		OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(pos, obs_module_text("Pos.BottomLeft"), 0);
	obs_property_list_add_int(pos, obs_module_text("Pos.BottomRight"), 1);
	obs_property_list_add_int(pos, obs_module_text("Pos.BottomCenter"), 2);
	obs_property_list_add_int(pos, obs_module_text("Pos.TopLeft"), 3);
	obs_property_list_add_int(pos, obs_module_text("Pos.TopRight"), 4);

	obs_properties_add_float(props, S_ROTATE,
				 obs_module_text("RotateSecs"), 2.0, 60.0,
				 1.0);

	return props;
}

static struct obs_source_info cam_frame_info = {
	.id = "cam_frame_source",
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW |
			OBS_SOURCE_SRGB,
	.get_name = cam_frame_get_name,
	.create = cam_frame_create,
	.destroy = cam_frame_destroy,
	.update = cam_frame_update,
	.video_tick = cam_frame_tick,
	.video_render = cam_frame_render,
	.get_width = cam_frame_width,
	.get_height = cam_frame_height,
	.get_defaults = cam_frame_defaults,
	.get_properties = cam_frame_properties,
	.icon_type = OBS_ICON_TYPE_COLOR,
};

bool obs_module_load(void)
{
	obs_register_source(&cam_frame_info);
	return true;
}
