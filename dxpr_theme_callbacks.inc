<?php

/**
 * @file
 * DXPR Theme helper functions.
 */

use Drupal\dxpr_theme\ThemeSettings;
use Drupal\Component\Serialization\Json;
use Drupal\Core\File\FileExists;
use Drupal\Core\File\FileSystemInterface;

/**
 * Helper function returns path of css cache file.
 *
 * @param string $theme
 *   Theme machine name.
 *
 * @return string
 *   A valid path of css cache file.
 */
function _dxpr_theme_css_cache_file($theme) {
  return 'public://dxpr_theme/css/themesettings-' . $theme . '.css';
}

/**
 * Write css files for the color settings.
 *
 * @param string $theme
 *   Theme machine name.
 *
 * phpcs:ignore
 * @deprecated This function is no longer needed. Kept for legacy reasons.
 */
function dxpr_theme_color_module_css_write($theme) {

}

/**
 * Theme CSS generator from DXPR Theme-settings.php.
 *
 * Custom theme settings might need a lot of CSS.
 * So we put it in a file for optimal performance.
 *
 * @param string $theme
 *   Theme name.
 */
function dxpr_theme_css_cache_build(string $theme) {
  $dxpr_theme_css_file = _dxpr_theme_css_cache_file($theme);
  $dir = 'public://dxpr_theme/css/';
  $dir_writable = \Drupal::service('file_system')
    ->prepareDirectory($dir, FileSystemInterface::CREATE_DIRECTORY);

  $palette = unserialize((ThemeSettings::get('color_palette', $theme) ?? ''), [
    'allowed_classes' => FALSE,
  ]) ?: NULL;

  // Colors missing from the saved palette, or all of them, come from the
  // default scheme; the merged loader respects sub-theme 'default' overrides.
  $palette = array_filter(is_array($palette) ? $palette : [], fn($color) => is_string($color) && $color !== '');
  $palette += _dxpr_theme_get_color_schemes($theme)['default']['colors'] ?? [];

  if (empty($palette)) {
    \Drupal::messenger()->addWarning(t('Could not create theme styles; please resave theme settings.'));
  }

  // Construct CSS file:
  $css = '';
  // Load Sooper Features CSS. scanDirectory() returns files in filesystem
  // order, so sort the callbacks by name for a deterministic stylesheet and
  // run the custom CSS callback last so site-specific CSS wins the cascade.
  $callbacks = [];
  foreach (\Drupal::service('file_system')->scanDirectory(\Drupal::service('extension.list.theme')->getPath('dxpr_theme') . '/features', '/css.inc/i') as $file) {
    require_once $file->uri;
    $function_name = basename($file->filename, '.inc');
    $function_name = str_replace('-', '_', $function_name);
    if (function_exists($function_name)) {
      $callbacks[$function_name] = $function_name;
    }
  }
  ksort($callbacks);
  if (isset($callbacks['custom_css_theme_settings_css'])) {
    unset($callbacks['custom_css_theme_settings_css']);
    $callbacks['custom_css_theme_settings_css'] = 'custom_css_theme_settings_css';
  }
  foreach ($callbacks as $function_name) {
    $function_name($theme, $css, $palette);
  }
  $file_object = \Drupal::service('file.repository')->writeData($css, $dxpr_theme_css_file, enum_exists(FileExists::class) ? FileExists::Replace : FileSystemInterface::EXISTS_REPLACE);
  if ($dir_writable && $file_object) {
    $message = t('DXPR Theme CSS file cache built for %theme', ['%theme' => $theme]);
    \Drupal::messenger()->addMessage($message);
    \Drupal::logger('dxpr_theme')->notice($message);
  }
  else {
    $message = t('Cannot write theme-settings file, please check your file system. (See status report page)');
    \Drupal::messenger()->addMessage($message, 'error');
    \Drupal::logger('dxpr_theme')->error($message);
  }

  // Clear CSS/JS aggregated files.
  \Drupal::service('asset.css.collection_optimizer')->deleteAll();
  \Drupal::service('asset.js.collection_optimizer')->deleteAll();
  // Reset the asset query string so browsers fetch fresh CSS/JS.
  if (\Drupal::hasService('asset.query_string')) {
    \Drupal::service('asset.query_string')->reset();
  }
  elseif (function_exists('_drupal_flush_css_js')) {
    _drupal_flush_css_js();
  }
  // Clear the render cache so pages pick up the new CSS.
  \Drupal::cache('render')->deleteAll();
  // Clear page-level caches so anonymous visitors get fresh responses.
  if (\Drupal::hasService('cache.page')) {
    \Drupal::cache('page')->deleteAll();
  }
  if (\Drupal::hasService('cache.dynamic_page_cache')) {
    \Drupal::cache('dynamic_page_cache')->deleteAll();
  }
  // Clear the discovery cache for library definitions.
  \Drupal::cache('discovery')->deleteAll();
  // Invalidate the library info cache.
  $library_discovery = \Drupal::service('library.discovery');
  if (method_exists($library_discovery, 'clear')) {
    $library_discovery->clear();
  }
  else {
    $library_discovery->clearCachedDefinitions();
  }
}

/**
 * Returns a settings value.
 *
 * @param string $key
 *   Key index in color.inc $info array.
 *
 * @return mixed
 *   Value for the given setting.
 */
function _dxpr_theme_get_const(string $key) {
  $settings = &drupal_static(__FUNCTION__, []);

  if (empty($settings)) {
    $path = \Drupal::service('extension.list.theme')->getPath('dxpr_theme');
    $filepath = sprintf('%s/%s/features/sooper-settings/theme-settings.json', DRUPAL_ROOT, $path);

    if ($path && file_exists($filepath)) {
      $json = file_get_contents($filepath);
      $settings = Json::decode($json);
    }
  }

  return $settings[$key] ?? NULL;
}

/**
 * Adds the specified theme setting as a css variable for given property.
 *
 * @param string $setting
 *   Theme setting machine name.
 * @param string $property
 *   CSS property to add.
 *
 * @return string
 *   CSS formatted property and value for given setting, or FALSE.
 */
function _dxpr_theme_settings_add_css(string $setting, string $property): string {
  if ($css_var = _dxpr_theme_setting_get_css_var($setting)) {
    return sprintf("  %s: %s;\n", $property, $css_var);
  }
  return '';
}

/**
 * Returns the CSS variable corresponding to given theme setting.
 *
 * Note that this only works for theme settings and not colors.
 *
 * @param string $setting
 *   Theme setting machine name.
 *
 * @return string
 *   CSS variable, e.g. "var(--prefix-name)".
 */
function _dxpr_theme_setting_get_css_var(string $setting): string {
  $value = ThemeSettings::get($setting);
  // A saved value of 0 (for example opacity 0) is a valid value.
  if ($value !== NULL && $value !== '' && $value !== FALSE) {
    $css_var = str_replace('_', '-', $setting);
    $prefix = _dxpr_theme_get_const('cssSettingPrefix');
    return sprintf("var(%s%s)", $prefix, $css_var);
  }
  return '';
}

/**
 * Helper determine font type.
 *
 * @param string $font
 *   The font name.
 * @param string $theme
 *   The theme machine name.
 *
 * @return string
 *   The font stack string.
 */
function _dxpr_theme_get_font($font, $theme) {
  if (substr($font, 0, 1) === '0') {
    $font = _dxpr_theme_format_google_font_name($font);
  }
  elseif (substr($font, 0, 1) === '1') {
    $font = _dxpr_theme_format_local_font_name($font);
  }
  else {
    $font = _dxpr_theme_font_stack($font);
  }
  return $font;
}

/**
 * Helper function to format the font name.
 *
 * Following a pattern that seems to hold for all google web fonts.
 *
 * @param string $key
 *   The google font name.
 *
 * @return string
 *   Formatted font string.
 */
function _dxpr_theme_format_google_font_name($key) {
  $font = explode(':', substr($key, 1));
  $font_basename = str_replace('+', ' ', $font[0]);
  $variant = $font[1];
  $goog_weight = '';
  switch ($variant) {
    case '100':
    case '100italic':
    case 'hairline':
      $goog_weight = ' Hairline';
      break;

    case '200':
    case '200italic':
    case 'extralight':
      $goog_weight = ' Extralight';
      break;

    case '300':
    case '300italic':
    case 'light':
      $goog_weight = ' Light';
      break;

    case '400':
    case '400italic':
    case 'regular':
      $goog_weight = ' Regular';
      break;

    case '500':
    case '500italic':
    case 'medium':
      $goog_weight = ' Medium';
      break;

    case '600':
    case '600italic':
    case 'semibold':
      $goog_weight = ' SemiBold';
      break;

    case '700':
    case '700italic':
    case 'bold':
    case 'bolditalic':
      $goog_weight = ' Bold';
      break;

    case '800':
    case '800italic':
    case 'extrabold':
      $goog_weight = ' Extrabold';
      break;

    case '900':
    case '900italic':
    case 'Black':
      $goog_weight = ' Black';
      break;
  }
  if (stristr($variant, 'italic') !== FALSE) {
    $goog_style = ' Italic';
  }
  else {
    $goog_style = '';
  }

  $goog_name = '"' . $font_basename . $goog_weight . $goog_style . '", "' . $font_basename . '"';
  return $goog_name;
}

/**
 * Helper function to read the font name from the key.
 *
 * The hard part was already done in theme-settings.php.
 *
 * @param string $key
 *   The local font key.
 *
 * @return string
 *   The local font name..
 */
function _dxpr_theme_format_local_font_name($key) {
  $font = explode('|', $key);
  return $font[2];
}

/**
 * Provides Font Stack values for theme settings.
 *
 * @param string $font
 *   The font name.
 *
 * @return string
 *   The font stack string.
 *
 * @see font_list()
 */
function _dxpr_theme_font_stack($font = NULL) {
  $fonts = [
    'SF_Segoe_Roboto' => '-apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Helvetica, Arial, sans-serif, "Apple Color Emoji", "Segoe UI Emoji", "Segoe UI Symbol"',
    'helvetica' => 'Arial, Helvetica, "Nimbus Sans L", "Liberation Sans", "FreeSans", sans-serif',
    'myriad' => '"myriad pro",myriad,calibri,arial,tahoma,verdana,sans-serif',
    'verdana' => 'Verdana, "Bitstream Vera Sans", Arial, sans-serif',
    'lucida' => '"Lucida Sans Unicode", "Lucida Sans", "Lucida Grande", "DejaVu Sans", Arial, sans-serif',
    'geneva' => '"Geneva", "Bitstream Vera Serif", "Tahoma", sans-serif',
    'tahoma' => 'Tahoma, Geneva, "DejaVu Sans Condensed", sans-serif',
    'trebuchet' => '"Trebuchet MS",Trebuchet,Tahoma,arial,verdana,sans',
    'century' => '"Century Gothic", "URW Gothic L", Helvetica, Arial, sans-serif',
    'garamond' => 'Garamond,"Times New Roman",Times,Century,Cambria,Georgia,serif',
    'georgia' => 'Georgia, "Bitstream Vera Serif", serif',
    'palatino' => '"Palatino Linotype", "URW Palladio L", "Book Antiqua", "Palatino", serif',
    'times' => '"Free Serif", "Times New Roman", Times, serif',
  ];

  // Return all font stacks if no specific font requested.
  if ($font === NULL) {
    return $fonts;
  }

  if (!isset($fonts[$font])) {
    $font = 'helvetica';
  }
  return $fonts[$font];
}

/**
 * Returns data from the color-settings.json file.
 *
 * Loads the base theme's color-settings.json and, when the active or
 * specified theme is a sub-theme, merges in any color-settings.json found
 * in the sub-theme's root directory. Sub-theme entries override base theme
 * entries with the same key.
 *
 * @param string|null $key
 *   Key index in color.inc $info array.
 * @param string|null $theme
 *   Theme machine name. When NULL the active theme is used.
 *
 * @return array
 *   Array containing requested data.
 */
function _dxpr_theme_get_color_inc(?string $key = NULL, ?string $theme = NULL): array {
  static $cache = [];

  // Determine the active theme when none was specified.
  if ($theme === NULL) {
    try {
      $theme = \Drupal::theme()->getActiveTheme()->getName();
    }
    catch (\Exception $e) {
      $theme = 'dxpr_theme';
    }
  }

  if (!isset($cache[$theme])) {
    $theme_list = \Drupal::service('extension.list.theme');

    // Load base theme settings.
    $base_path = $theme_list->getPath('dxpr_theme');
    $base_file = sprintf('%s/%s/features/sooper-colors/color-settings.json', DRUPAL_ROOT, $base_path);
    $settings = [];
    if ($base_path && file_exists($base_file)) {
      $settings = Json::decode(file_get_contents($base_file)) ?: [];
    }

    // Merge sub-theme overrides when the theme is not the base theme itself.
    if ($theme !== 'dxpr_theme') {
      try {
        $sub_path = $theme_list->getPath($theme);
      }
      catch (\Exception $e) {
        $sub_path = NULL;
      }
      if ($sub_path) {
        $sub_file = sprintf('%s/%s/color-settings.json', DRUPAL_ROOT, $sub_path);
        if (file_exists($sub_file)) {
          $sub_settings = Json::decode(file_get_contents($sub_file)) ?: [];
          foreach ($sub_settings as $section => $values) {
            if (is_array($values) && isset($settings[$section]) && is_array($settings[$section])) {
              $settings[$section] = array_merge($settings[$section], $values);
            }
            else {
              $settings[$section] = $values;
            }
          }
        }
      }
    }

    $cache[$theme] = $settings;
  }

  $settings = $cache[$theme];
  if ($settings) {
    return $key ? ($settings[$key] ?? []) : $settings;
  }

  return [];
}

/**
 * Returns the color field keys.
 *
 * @param string|null $theme
 *   Theme machine name. When NULL the active theme is used.
 *
 * @return array
 *   The 'fields' sub-array.
 */
function _dxpr_theme_get_color_names(?string $theme = NULL): array {
  return _dxpr_theme_get_color_inc('fields', $theme);
}

/**
 * Returns the color schemes.
 *
 * @param string|null $theme
 *   Theme machine name. When NULL the active theme is used.
 *
 * @return array
 *   The 'schemes' sub-array.
 */
function _dxpr_theme_get_color_schemes(?string $theme = NULL): array {
  return _dxpr_theme_get_color_inc('schemes', $theme);
}

/**
 * Returns the specified color scheme.
 *
 * @param string $scheme
 *   The color scheme machine name.
 * @param string|null $theme
 *   Theme machine name. When NULL the active theme is used.
 *
 * @return array
 *   The specified color scheme indexed by color machine names.
 */
function _dxpr_theme_get_color_scheme(string $scheme = 'default', ?string $theme = NULL): array {
  $schemes = _dxpr_theme_get_color_schemes($theme);
  return $schemes[$scheme]['colors'] ?? ($schemes['default']['colors'] ?? []);
}

/**
 * Color options for theme settings.
 *
 * @param string $theme
 *   Theme machine name.
 *
 * @return array
 *   Color options.
 */
function _dxpr_theme_color_options($theme) {
  $colors = [
    '' => t('None (Theme Default)'),
    'white' => t('White'),
    'custom' => t('Custom Color'),
  ];
  $theme_colors = _dxpr_theme_get_color_names($theme);
  $colors = array_merge($colors, $theme_colors);
  return $colors;
}

/**
 * Returns the variants Google Fonts provides for a family.
 *
 * @param string $family
 *   Font family name as listed in google-webfonts.json (spaces, not plus).
 *
 * @return string[]
 *   Variant keys such as "regular", "700" or "700italic"; empty if unknown.
 */
function _dxpr_theme_google_font_variants(string $family): array {
  $fonts = &drupal_static(__FUNCTION__);
  if ($fonts === NULL) {
    $fonts = [];
    $path = \Drupal::service('extension.list.theme')->getPath('dxpr_theme');
    $filepath = sprintf('%s/%s/features/sooper-fonts/google-webfonts.json', DRUPAL_ROOT, $path);
    if (file_exists($filepath)) {
      foreach (Json::decode(file_get_contents($filepath)) ?: [] as $font) {
        if (!empty($font['family'])) {
          $fonts[$font['family']] = $font['variants'] ?? [];
        }
      }
    }
  }
  return $fonts[$family] ?? [];
}

/**
 * Describes the bold face that bold headings need for a Google headings font.
 *
 * @param string|null $theme
 *   Theme machine name, or NULL for the active theme.
 *
 * @return array|null
 *   NULL when the headings font is not a Google font. Otherwise an array with
 *   "family" (as used in font keys, plus-separated), "variant" ("700" or
 *   "700italic"), "available" (the family provides that variant) and
 *   "already_bold" (the picked variant is a bold face already).
 */
function _dxpr_theme_headings_bold_font(?string $theme = NULL): ?array {
  $font_key = ThemeSettings::get('headings_font_face', $theme);
  if (!is_string($font_key) || substr($font_key, 0, 1) !== '0') {
    return NULL;
  }
  $font_parts = explode(':', substr($font_key, 1));
  $variant = $font_parts[1] ?? '';
  $italic = stripos($variant, 'italic') !== FALSE;
  $bold_variant = $italic ? '700italic' : '700';
  $variants = _dxpr_theme_google_font_variants(str_replace('+', ' ', $font_parts[0]));

  return [
    'family' => $font_parts[0],
    'variant' => $bold_variant,
    'available' => in_array($bold_variant, $variants, TRUE),
    'already_bold' => str_starts_with($variant, '700') || str_starts_with($variant, 'bold'),
  ];
}
