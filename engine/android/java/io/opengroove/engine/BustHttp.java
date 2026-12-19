package io.opengroove.engine;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;

/**
 * One HTTP(S) request with the system's own client, for the engine's RetroAchievements requests
 * (src/cheevos/cheevos_http.c), which calls it from its worker threads.
 */
public final class BustHttp {
	private BustHttp() {
	}

	/**
	 * A GET of url, or a POST of post (as contentType) when it is not null. The answer: the HTTP status in four bytes,
	 * most significant first, then the body; null when no answer came.
	 */
	public static byte[] request(String url, String post, String contentType, String userAgent) {
		HttpURLConnection c = null;
		try {
			c = (HttpURLConnection) new URL(url).openConnection();
			c.setConnectTimeout(10000);
			c.setReadTimeout(30000);
			c.setUseCaches(false);
			c.setRequestProperty("User-Agent", userAgent);
			if (post != null) {
				byte[] form = post.getBytes("UTF-8");
				c.setDoOutput(true);
				c.setRequestMethod("POST");
				if (contentType != null) {
					c.setRequestProperty("Content-Type", contentType);
				}
				c.setFixedLengthStreamingMode(form.length);
				OutputStream o = c.getOutputStream();
				o.write(form);
				o.close();
			}
			int status = c.getResponseCode();
			ByteArrayOutputStream out = new ByteArrayOutputStream();
			out.write(status >>> 24);
			out.write(status >>> 16);
			out.write(status >>> 8);
			out.write(status);
			InputStream in = status >= 400 ? c.getErrorStream() : c.getInputStream();
			if (in != null) {
				byte[] buf = new byte[8192];
				for (int n; (n = in.read(buf)) > 0 && out.size() < MAX;) {
					out.write(buf, 0, n);
				}
				in.close();
			}
			return out.size() < MAX ? out.toByteArray() : null;
		} catch (Exception e) {
			return null;
		} finally {
			if (c != null) {
				c.disconnect();
			}
		}
	}

	private static final int MAX = 8 << 20;   // the body's limit, as the engine's (RA_HTTP_BODY_MAX)
}
