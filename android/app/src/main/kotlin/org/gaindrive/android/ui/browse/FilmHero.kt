package org.gaindrive.android.ui.browse

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.BiasAlignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import org.gaindrive.android.ui.components.CoverArt

/**
 * A film's or series' poster at the full width of its pane, running into the
 * pane's background, with the title over the fade. For a TV, where the square
 * crop of a 2:3 poster throws away most of the picture.
 *
 * Cropped to 4:3, towards the top: a poster at full width in its own shape
 * is taller than the screen, and its bottom is mostly a billing block, which
 * the title drawn here replaces.
 */
@Composable
fun FilmHero(
	url: String?,
	title: String,
	meta: String,
	modifier: Modifier = Modifier,
	below: @Composable () -> Unit = {},
) {
	val fadeTo = MaterialTheme.colorScheme.background
	Box(modifier = modifier.fillMaxWidth().aspectRatio(4f / 3f)) {
		CoverArt(
			url = url,
			contentDescription = title,
			modifier = Modifier.fillMaxSize(),
			cornerRadius = 0.dp,
			alignment = BiasAlignment(0f, -0.4f),
		)
		// A fade rather than a box behind the text: no edge between picture
		// and pane, and the text sits on what is by then plain background.
		Box(
			modifier = Modifier
				.fillMaxSize()
				.background(
					Brush.verticalGradient(
						0.35f to Color.Transparent,
						0.8f to fadeTo.copy(alpha = 0.9f),
						1f to fadeTo,
					)
				),
		)
		Column(
			modifier = Modifier
				.align(Alignment.BottomStart)
				.padding(horizontal = 16.dp, vertical = 8.dp),
		) {
			Text(text = title, style = MaterialTheme.typography.headlineMedium)
			if (meta.isNotEmpty()) {
				Text(
					text = meta,
					style = MaterialTheme.typography.bodyMedium,
					color = MaterialTheme.colorScheme.onSurfaceVariant,
				)
			}
			below()
		}
	}
}
