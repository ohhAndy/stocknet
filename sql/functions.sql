-- functions.sql
-- Stats functions and the unified price view.
CREATE OR REPLACE FUNCTION get_accepted_friends(p_username VARCHAR)
RETURNS TABLE(other_user VARCHAR, updated_at TIMESTAMPTZ) AS $$
	SELECT
		CASE
			WHEN f.requester = p_username THEN f.requestee
			ELSE f.requester
		END AS other_user,
		f.updated_at
	FROM Friendships f
	WHERE f.status = 'ACCEPTED'
	  AND (f.requester = p_username OR f.requestee = p_username)
	ORDER BY other_user;
$$ LANGUAGE sql STABLE;

CREATE OR REPLACE FUNCTION get_accessible_lists(p_username VARCHAR)
RETURNS TABLE(
	list_id INT,
	creator_username VARCHAR,
	name VARCHAR,
	is_public BOOLEAN,
	is_shared_with_me BOOLEAN
) AS $$
	SELECT
		sl.list_id,
		sl.creator_username,
		sl.name,
		sl.is_public,
		(sw.username IS NOT NULL) AS is_shared_with_me
	FROM StockLists sl
	LEFT JOIN SharedWith sw
		   ON sw.list_id = sl.list_id
		  AND sw.username = p_username
	WHERE sl.creator_username = p_username
	   OR sl.is_public
	   OR sw.username IS NOT NULL
	ORDER BY sl.creator_username, sl.name;
$$ LANGUAGE sql STABLE;

CREATE OR REPLACE FUNCTION can_user_access_list(p_list_id INT, p_username VARCHAR)
RETURNS BOOLEAN AS $$
	SELECT EXISTS (
		SELECT 1
		FROM StockLists sl
		LEFT JOIN SharedWith sw
			   ON sw.list_id = sl.list_id
			  AND sw.username = p_username
		WHERE sl.list_id = p_list_id
		  AND (sl.creator_username = p_username OR sl.is_public OR sw.username IS NOT NULL)
	);
$$ LANGUAGE sql STABLE;
