#include "bn_core.h"
#include "bn_keypad.h"
#include "bn_fixed.h"
#include "bn_algorithm.h"
#include "bn_math.h"
#include "bn_vector.h"
#include "bn_optional.h"
#include "bn_sprite_ptr.h"
#include "bn_regular_bg_ptr.h"
#include "bn_sound_items.h"
#include "bn_bg_palettes.h"
#include "bn_sprite_palettes.h"
#include "bn_colors.h"

#include "bn_sprite_items_hero.h"
#include "bn_sprite_items_enemy.h"
#include "bn_sprite_items_life.h"
#include "bn_sprite_items_title.h"
#include "bn_regular_bg_items_background.h"
#include "bn_regular_bg_items_background2.h"
#include "bn_regular_bg_items_cover.h"

// Coordenadas del mundo: (0, 0) es el centro del fondo (512x256).
// Pantalla GBA: 240x160. x crece a la derecha, y crece hacia abajo.

namespace
{
    struct platform
    {
        int x1;
        int x2;
        int top;
    };

    struct enemy_spawn
    {
        int x;
        int feet_y;
        int min_x;
        int max_x;
    };

    // Zona 1 y zona 2: plataformas (deben coincidir con lo dibujado en el fondo)
    constexpr platform zone1_platforms[] = {
        { -156, -76, 12 },
        {    4,  84, -8 },
        {  124, 204, -28 },
    };

    constexpr platform zone2_platforms[] = {
        { -186, -126, 24 },
        {  -56,   14, 4 },
        {   74,  144, -16 },
    };

    // Enemigos de cada zona (x inicial, altura de los pies, límites de patrulla)
    constexpr enemy_spawn zone1_enemies[] = {
        { -60, 48, -100, 20 },
        {  40, -8,    8, 80 },
        { 170, 48,  120, 225 },
        { 160, -28, 130, 200 },
    };

    constexpr enemy_spawn zone2_enemies[] = {
        { -90, 48, -120, -30 },
        { -20,  4,  -52, 10 },
        { 150, 48,   60, 225 },
        { 110, -16,  78, 142 },
    };

    constexpr int platform_count = 3;
    constexpr int enemy_count = 4;

    constexpr int ground_top = 48;       // altura del suelo
    constexpr int feet_offset = 30;      // del centro del sprite de Hornet a sus pies
    constexpr int enemy_center_offset = 16;
    constexpr int edge_limit = 240;
    constexpr int camera_limit = 136;    // 256 - 120

    constexpr bn::fixed gravity = 0.25;
    constexpr bn::fixed jump_speed = -5;
    constexpr bn::fixed move_speed = 1.5;
    constexpr bn::fixed enemy_speed = 0.4;

    constexpr int max_lives = 5;
    constexpr int invulnerable_frames = 90;

    // Cuadros de la hoja de sprites de Hornet
    constexpr int frame_idle = 0;
    constexpr int frame_walk_first = 1;   // 1..4
    constexpr int walk_frames = 4;
    constexpr int frame_jump_up = 5;
    constexpr int frame_jump_mid = 6;
    constexpr int frame_jump_down = 7;
    constexpr int walk_wait = 6;          // updates entre cuadros
    constexpr int frame_attack_first = 8; // 8..11
    constexpr int attack_frames = 4;
    constexpr int attack_wait = 4;        // updates entre cuadros del ataque

    struct enemy
    {
        enemy(const enemy_spawn& spawn) :
            sprite(bn::sprite_items::enemy.create_sprite(spawn.x, spawn.feet_y - enemy_center_offset)),
            x(spawn.x),
            feet_y(spawn.feet_y),
            min_x(spawn.min_x),
            max_x(spawn.max_x)
        {
        }

        bn::sprite_ptr sprite;
        bn::fixed x;
        int feet_y;
        int min_x;
        int max_x;
        int dir = 1;
        bool alive = true;
        int anim = 0;
    };

    bool overlaps(bn::fixed ax1, bn::fixed ax2, bn::fixed ay1, bn::fixed ay2,
                  bn::fixed bx1, bn::fixed bx2, bn::fixed by1, bn::fixed by2)
    {
        return ax1 < bx2 && ax2 > bx1 && ay1 < by2 && ay2 > by1;
    }

    // Fundido a negro de toda la pantalla (0 = normal, 1 = negro)
    void set_screen_fade(bn::fixed intensity)
    {
        bn::bg_palettes::set_fade(bn::colors::black, intensity);
        bn::sprite_palettes::set_fade(bn::colors::black, intensity);
    }
}

int main()
{
    bn::core::init();

    // Pantalla de título con la carátula: START (o A) para empezar
    {
        bn::regular_bg_ptr cover = bn::regular_bg_items::cover.create_bg(0, 0);

        while(! bn::keypad::start_pressed() && ! bn::keypad::a_pressed())
        {
            bn::core::update();
        }
    }

    bn::optional<bn::regular_bg_ptr> bg;
    bn::sprite_ptr hero = bn::sprite_items::hero.create_sprite(0, 0);
    hero.set_horizontal_flip(true);  // la hoja de sprites mira a la izquierda; empieza mirando a la derecha

    bn::vector<enemy, enemy_count> enemies;
    bn::vector<bn::sprite_ptr, max_lives> masks;
    bn::vector<bn::sprite_ptr, 2> title_sprites;
    int title_timer = 0;

    for(int i = 0; i < max_lives; ++i)
    {
        masks.push_back(bn::sprite_items::life.create_sprite(-108 + i * 14, -68));
    }

    int zone = 0;
    int lives = max_lives;
    int invulnerable = 0;
    bn::fixed x = -200;
    bn::fixed feet_y = ground_top;
    bn::fixed vy = 0;
    bool on_ground = true;
    bool facing_right = true;
    int walk_counter = 0;
    bool attacking = false;
    int attack_timer = 0;
    bool dying = false;
    int death_timer = 0;
    int fade_in_timer = 0;

    auto refresh_masks = [&]()
    {
        for(int i = 0; i < max_lives; ++i)
        {
            masks[i].set_tiles(bn::sprite_items::life.tiles_item(), i < lives ? 0 : 1);
        }
    };

    auto show_title = [&]()
    {
        title_sprites.clear();
        bn::sprite_ptr title_left = bn::sprite_items::title.create_sprite(-32, -56);
        title_left.set_tiles(bn::sprite_items::title.tiles_item(), 0);
        title_sprites.push_back(title_left);
        bn::sprite_ptr title_right = bn::sprite_items::title.create_sprite(32, -56);
        title_right.set_tiles(bn::sprite_items::title.tiles_item(), 1);
        title_sprites.push_back(title_right);
        title_timer = 200;
    };

    auto load_zone = [&](int new_zone)
    {
        zone = new_zone;
        bg.reset();  // libera la VRAM del fondo anterior antes de cargar el nuevo
        enemies.clear();

        if(zone == 0)
        {
            bg = bn::regular_bg_items::background.create_bg(0, 0);

            for(int i = 0; i < enemy_count; ++i)
            {
                enemies.emplace_back(zone1_enemies[i]);
            }
        }
        else
        {
            bg = bn::regular_bg_items::background2.create_bg(0, 0);

            for(int i = 0; i < enemy_count; ++i)
            {
                enemies.emplace_back(zone2_enemies[i]);
            }
        }
    };

    auto restart_game = [&]()
    {
        lives = max_lives;
        invulnerable = 60;
        x = zone == 0 ? bn::fixed(-200) : bn::fixed(-edge_limit + 8);
        feet_y = ground_top;
        vy = 0;
        on_ground = true;
        attacking = false;
        attack_timer = 0;
        title_sprites.clear();
        title_timer = 0;
        load_zone(zone);
        refresh_masks();
    };

    load_zone(0);
    refresh_masks();

    while(true)
    {
        // Secuencia de muerte: Hornet cae parpadeando, la pantalla se funde a negro
        // y reaparece al inicio de la zona con todas sus máscaras
        if(dying)
        {
            ++death_timer;
            vy += gravity;
            feet_y += vy;
            hero.set_tiles(bn::sprite_items::hero.tiles_item(), frame_jump_down);
            hero.set_visible((death_timer / 3) % 2 == 0);

            if(death_timer > 50)
            {
                set_screen_fade(bn::min(bn::fixed(1), bn::fixed(death_timer - 50) / 40));
            }

            if(death_timer >= 100)
            {
                dying = false;
                restart_game();
                hero.set_visible(true);
                fade_in_timer = 30;
                set_screen_fade(1);
            }

            bn::fixed death_camera_x = bn::clamp(x, bn::fixed(-camera_limit), bn::fixed(camera_limit));
            bg->set_x(-death_camera_x);
            hero.set_position(x - death_camera_x, feet_y - feet_offset);

            for(enemy& e : enemies)
            {
                e.sprite.set_position(e.x - death_camera_x, e.feet_y - enemy_center_offset);
            }

            bn::core::update();
            continue;
        }

        // Fundido de entrada tras reaparecer
        if(fade_in_timer > 0)
        {
            --fade_in_timer;
            set_screen_fade(bn::fixed(fade_in_timer) / 30);
        }

        const platform* platforms = zone == 0 ? zone1_platforms : zone2_platforms;

        // Movimiento horizontal
        bool moving = false;

        if(bn::keypad::left_held())
        {
            x -= move_speed;
            hero.set_horizontal_flip(false);
            facing_right = false;
            moving = true;
        }
        else if(bn::keypad::right_held())
        {
            x += move_speed;
            hero.set_horizontal_flip(true);
            facing_right = true;
            moving = true;
        }

        x = bn::clamp(x, bn::fixed(-edge_limit), bn::fixed(edge_limit));

        // Paso a la siguiente zona al llegar al borde derecho
        if(zone == 0 && x >= edge_limit - 4)
        {
            x = -edge_limit + 8;
            feet_y = ground_top;
            vy = 0;
            on_ground = true;
            load_zone(1);
            platforms = zone2_platforms;
            show_title();  // "MOSS GROTTO" arriba al entrar a la zona nueva
        }

        // Salto (botón B)
        if(bn::keypad::b_pressed() && on_ground)
        {
            vy = jump_speed;
            on_ground = false;
            bn::sound_items::jump.play();
        }

        // Ataque (botón A)
        if(bn::keypad::a_pressed() && ! attacking)
        {
            attacking = true;
            attack_timer = 0;
            bn::sound_items::slash.play();
        }

        // Gravedad y colisiones (solo se aterriza cayendo)
        bn::fixed previous_feet_y = feet_y;
        vy += gravity;
        feet_y += vy;
        on_ground = false;

        if(vy >= 0)
        {
            int best_top = 100000;

            if(previous_feet_y <= ground_top && feet_y >= ground_top)
            {
                best_top = ground_top;
            }

            for(int i = 0; i < platform_count; ++i)
            {
                const platform& p = platforms[i];

                if(x >= p.x1 && x <= p.x2 && previous_feet_y <= p.top && feet_y >= p.top)
                {
                    best_top = bn::min(best_top, p.top);
                }
            }

            if(best_top != 100000)
            {
                feet_y = best_top;
                vy = 0;
                on_ground = true;
            }
        }

        // Enemigos: patrullan de un lado a otro
        for(enemy& e : enemies)
        {
            if(e.alive)
            {
                e.x += enemy_speed * e.dir;

                if(e.x <= e.min_x)
                {
                    e.x = e.min_x;
                    e.dir = 1;
                }
                else if(e.x >= e.max_x)
                {
                    e.x = e.max_x;
                    e.dir = -1;
                }

                ++e.anim;
                e.sprite.set_tiles(bn::sprite_items::enemy.tiles_item(), (e.anim / 12) % 2);
                e.sprite.set_horizontal_flip(e.dir < 0);
            }
        }

        // Ataque de Hornet: golpea a los enemigos delante de ella
        if(attacking)
        {
            bn::fixed ax1 = facing_right ? x : x - 44;
            bn::fixed ax2 = facing_right ? x + 44 : x;

            for(enemy& e : enemies)
            {
                if(e.alive && overlaps(ax1, ax2, feet_y - 30, feet_y + 2,
                                       e.x - 12, e.x + 12, bn::fixed(e.feet_y - 20), bn::fixed(e.feet_y)))
                {
                    e.alive = false;
                    e.sprite.set_visible(false);
                }
            }
        }

        // Daño: tocar a un enemigo quita una máscara
        if(invulnerable > 0)
        {
            --invulnerable;
        }
        else
        {
            for(enemy& e : enemies)
            {
                if(e.alive && overlaps(x - 8, x + 8, feet_y - 28, feet_y,
                                       e.x - 11, e.x + 11, bn::fixed(e.feet_y - 20), bn::fixed(e.feet_y)))
                {
                    --lives;
                    invulnerable = invulnerable_frames;
                    vy = -3;
                    on_ground = false;
                    x += x < e.x ? -20 : 20;
                    x = bn::clamp(x, bn::fixed(-edge_limit), bn::fixed(edge_limit));
                    refresh_masks();
                    break;
                }
            }

            if(lives <= 0)
            {
                bn::sound_items::death.play();
                dying = true;
                death_timer = 0;
                vy = -4;
                attacking = false;
                title_sprites.clear();
                title_timer = 0;
            }
        }

        // Animación de Hornet
        int frame = frame_idle;

        if(attacking)
        {
            frame = frame_attack_first + attack_timer / attack_wait;
            ++attack_timer;

            if(attack_timer >= attack_frames * attack_wait)
            {
                attacking = false;
            }
        }
        else if(! on_ground)
        {
            if(vy < -1)
            {
                frame = frame_jump_up;
            }
            else if(vy <= 1)
            {
                frame = frame_jump_mid;
            }
            else
            {
                frame = frame_jump_down;
            }

            walk_counter = 0;
        }
        else if(moving)
        {
            frame = frame_walk_first + (walk_counter / walk_wait) % walk_frames;
            ++walk_counter;
        }
        else
        {
            walk_counter = 0;
        }

        hero.set_tiles(bn::sprite_items::hero.tiles_item(), frame);
        hero.set_visible(invulnerable == 0 || (invulnerable / 4) % 2 == 0);

        // Título de la zona: se queda unos segundos y parpadea al final
        if(title_timer > 0)
        {
            --title_timer;

            if(title_timer == 0)
            {
                title_sprites.clear();
            }
            else if(title_timer < 40)
            {
                bool visible = (title_timer / 5) % 2 == 0;

                for(bn::sprite_ptr& title_sprite : title_sprites)
                {
                    title_sprite.set_visible(visible);
                }
            }
        }

        // Cámara
        bn::fixed camera_x = bn::clamp(x, bn::fixed(-camera_limit), bn::fixed(camera_limit));
        bg->set_x(-camera_x);
        hero.set_position(x - camera_x, feet_y - feet_offset);

        for(enemy& e : enemies)
        {
            e.sprite.set_position(e.x - camera_x, e.feet_y - enemy_center_offset);
        }

        bn::core::update();
    }
}
